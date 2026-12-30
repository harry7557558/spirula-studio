// ViewportPanel.cpp -- see ViewportPanel.h.

#include "app/gui/ViewportPanel.h"
#include "app/gui/CursorZoom.h"
#include "checkpoint/SplatPly.h"
#include "app/gui/ViewBookmarks.h"
#include "data/FrustumTemplate.h"

#include "app/gui/Layout.h"

#include "app/TrainerCore.h"
#include "app/gui/Ui.h"

#include "i18n/catalog/Dataset.h"
#include "i18n/catalog/Gui.h"
#include "i18n/catalog/TrainFields.h"
#include "app/gui/GlLoader.h"   // GL types + 1.1 entry points
#include "app/gui/render/Panorama.h"
#include "app/gui/render/ThinLens.h"
#include "checkpoint/BackgroundExport.h"

#include "imgui.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include "core/Env.h"

namespace msg = spirula::i18n::msg::gui;

namespace gui {

namespace {

int g_view_keys_frame = -2;   // the last frame a viewport with saved views was hovered

// Camera models offered by the web client (viewer.html #camera-model), with
// per-model FOV ranges (viewer.html FOV_RANGE; EQUIRECTANGULAR is a fixed
// full-sphere view with no FOV).
struct ViewerCamModel {
    const char* name;      // engine camera_model string -- never translated
    const spirula::i18n::Msg* label;
    float fov_min, fov_max;
};
const ViewerCamModel kViewerCameraModels[] = {
    {"PINHOLE",         &msg::cam_perspective,          10, 150},
    {"FISHEYE",         &msg::cam_fisheye_equidistant,  10, 360},
    {"EQUISOLID",       &msg::cam_fisheye_equisolid,    10, 360},
    {"EQUIRECTANGULAR", &msg::cam_equirectangular,       0, 0},
    {"ORTHOGRAPHIC",    &msg::view_orthographic,        10, 150},
};

// fovToIntrinsics port: inverting the actual projection (not the pinhole tan
// map) makes the slider a true field of view for the fisheye models.
void fov_to_intrinsics(float fov_deg, int w, const char* model,
                       float& fx, float& fy) {
    float fov_rad = fov_deg * 3.14159265358979f / 180.0f;
    if (!std::strcmp(model, "FISHEYE"))
        fx = (w / 2.0f) / (fov_rad / 2.0f);                     // r = f*theta
    else if (!std::strcmp(model, "EQUISOLID"))
        fx = (w / 2.0f) / (2.0f * std::sin(fov_rad / 4.0f));    // r = 2f sin(theta/2)
    else
        fx = (w / 2.0f) / std::tan(fov_rad / 2.0f);             // pinhole
    fy = fx;
}

// An axis snap turns the view over this long rather than jumping: the eye
// keeps track of which way up the model is.
constexpr double kSnapSeconds = 0.18;
// A saved view glides in over this long: far enough to follow, short enough
// not to wait for.
constexpr double kGlideSeconds = 0.3;

void quat_slerp(const float a[4], const float b[4], float t, float out[4]) {
    float d = a[0]*b[0] + a[1]*b[1] + a[2]*b[2] + a[3]*b[3];
    float sgn = d < 0 ? -1.0f : 1.0f;
    d = std::fabs(d);
    float ka = 1.0f - t, kb = t;
    if (d < 0.9995f) {
        const float th = std::acos(d), sn = std::sin(th);
        ka = std::sin((1.0f - t) * th) / sn;
        kb = std::sin(t * th) / sn;
    }
    float n = 0.0f;
    for (int i = 0; i < 4; i++) {
        out[i] = ka * a[i] + kb * sgn * b[i];
        n += out[i] * out[i];
    }
    n = std::sqrt(std::max(n, 1e-20f));
    for (int i = 0; i < 4; i++) out[i] /= n;
}

// a after b, both row-major 3x4.
void compose_3x4(const float a[12], const float b[12], float out[12]) {
    float o[12];
    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 4; c++) {
            float v = c == 3 ? a[r*4+3] : 0.0f;
            for (int k = 0; k < 3; k++) v += a[r*4+k] * b[k*4+c];
            o[r*4+c] = v;
        }
    }
    std::memcpy(out, o, sizeof o);
}

// The eye relative to the pivot, in the camera's own axes.
void eye_offset(const NavCamera& c, float out[3]) {
    float m[12];
    c.c2w(m);
    const float d[3] = {c.pos[0] - c.target[0], c.pos[1] - c.target[1],
                        c.pos[2] - c.target[2]};
    for (int k = 0; k < 3; k++) out[k] = m[0*4+k]*d[0] + m[1*4+k]*d[1] + m[2*4+k]*d[2];
}

bool same_pose(const NavCamera& a, const NavCamera& b) {
    return std::memcmp(a.pos, b.pos, sizeof a.pos) == 0 &&
           std::memcmp(a.rot, b.rot, sizeof a.rot) == 0 &&
           std::memcmp(a.target, b.target, sizeof a.target) == 0;
}

}  // namespace

// ---------------------------------------------------------------------------
// Framing + camera math
// ---------------------------------------------------------------------------

bool ViewportPanel::view_keys_live() {
    return g_view_keys_frame >= ImGui::GetFrameCount() - 1;
}

void ViewportPanel::reset_pose(float radius) {
    // The web viewer's cam.reset() about the chosen centre: target = centre,
    // pos = centre + up, looking down it, then orbit(0, -250).
    float c[3];
    center_shared(c);
    const float* u = _cam.world_up;
    for (int k = 0; k < 3; k++) {
        _cam.pos[k] = c[k] + u[k];
        _cam.target[k] = c[k];
    }
    // The shortest turn taking the camera's back axis, +Z, onto `u`.
    if (u[2] < -0.9999f) {
        _cam.rot[0] = 1; _cam.rot[1] = _cam.rot[2] = _cam.rot[3] = 0;
    } else {
        const float w = 1.0f + u[2];
        const float n = std::sqrt(u[1]*u[1] + u[0]*u[0] + w*w);
        _cam.rot[0] = -u[1] / n; _cam.rot[1] = u[0] / n; _cam.rot[2] = 0; _cam.rot[3] = w / n;
    }
    _cam.orbit(0, -250);
    _home = _cam;
    _home_dist = radius;
    _dirty = true;
}

void ViewportPanel::set_centers(const dsparse::CenterTable* centers, bool has_cameras) {
    _centers_known = centers != nullptr;
    _center_has_cameras = has_cameras;
    if (centers) _centers = *centers;
}

int ViewportPanel::effective_center_mode() const {
    using M = dsparse::CenterMode;
    if (_center_mode == kVolumeCenter)
        return has_volume() ? kVolumeCenter : _centers_known ? effective_center_mode_of((int)M::CameraMedian) : 0;
    return effective_center_mode_of(_center_mode);
}

int ViewportPanel::effective_center_mode_of(int mode) const {
    using M = dsparse::CenterMode;
    if (_center_has_cameras) return mode;
    switch ((M)mode) {
        case M::CameraMedian: return (int)M::PointMedian;
        case M::CameraMean:
        case M::CameraFocus:  return (int)M::PointMean;
        default:              return mode;
    }
}

void ViewportPanel::center_shared(float out[3]) const {
    const int mode = effective_center_mode();
    if (mode == kVolumeCenter) {
        shared_point(_volume_center, out);
        return;
    }
    if (!_centers_known) {
        out[0] = out[1] = out[2] = 0.0f;
        return;
    }
    shared_point(_centers[_center_mode == kVolumeCenter ? mode : _center_mode].data(), out);
}

void ViewportPanel::adopt_volume_center() {
    double c[3];
    if (!has_volume() || !dsparse::grid_center(*_volume, c)) {
        if (_center_mode == kVolumeCenter) {
            _center_mode = (int)dsparse::CenterMode::CameraMedian;
            pivot_on_center();
        }
        return;
    }
    double m[3];
    _volume_m2v.inverse().apply(c, m);
    for (int k = 0; k < 3; k++) _volume_center[k] = (float)m[k];
    // The default with a volume; a view still at home is framed about it.
    const bool at_home = same_pose(_cam, _home);
    _center_mode = kVolumeCenter;
    _auto_center = false;
    if (at_home) reset_pose(_home_dist);
    else pivot_on_center();
}

void ViewportPanel::compute_framing(const spirula::TrainerSession& session) {
    reset_pose(1.0f);

    // Scene radius (drives only the preview depth range): spread of the
    // camera positions in the client frame.
    const auto& ds = session.ds;
    double A[16];
    dsparse::train_to_normalized_inverse(ds, A);
    double radius = 1.0;
    for (int64_t i = 0; i < ds.num_cameras; i++) {
        float p[3] = {ds.c2w[i*12 + 3], ds.c2w[i*12 + 7], ds.c2w[i*12 + 11]};
        double q[3];
        for (int r = 0; r < 3; r++)
            q[r] = A[r*4+0]*p[0] + A[r*4+1]*p[1] + A[r*4+2]*p[2] + A[r*4+3];
        radius = std::max(radius, std::sqrt(q[0]*q[0] + q[1]*q[1] + q[2]*q[2]));
    }
    _home_dist = (float)radius;
    _dirty = true;
}

bool ViewportPanel::maybe_frame(const spirula::TrainerSession& session) {
    std::string key = session.cfg.data + ":" +
        std::to_string(session.ds.num_cameras) + ":" +
        std::to_string(session.ds.points.num());
    const bool first = key != _framed_key;
    adopt_gauge(session.ds, first);
    if (!first) return false;
    _framed_key = key;
    const dsparse::CenterTable centers = dsparse::scene_centers(session.ds);
    set_centers(&centers, session.ds.num_cameras > 0);
    follow_navigation_hint(session.ds, true);
    compute_framing(session);
    _show_cams = true;   // default on for a fresh dataset preview
    return true;
}

void ViewportPanel::pivot_on_center() {
    float c[3];
    center_shared(c);
    recenter_at(c);
    const NavCamera live = _cam;
    reset_pose(_home_dist);
    _cam = live;
}

void ViewportPanel::follow_navigation_hint(const ParsedDataset& ds, bool first) {
    if (first) _auto_nav_mode = _auto_center = true;
    if (!_auto_nav_mode && !_auto_center) return;
    const auto hint = dsparse::navigation_hint(ds.c2w.data(), ds.num_cameras);
    bool repivot = false;
    if (_auto_nav_mode) {
        const NavCamera::Mode mode = hint.orbit ? NavCamera::Turntable : NavCamera::Fps;
        // Looking around in first person leaves the target off the view axis.
        repivot = hint.orbit && mode != _cam.mode;
        _cam.mode = mode;
    }
    const int center = (int)(hint.pivot_focus ? dsparse::CenterMode::CameraFocus
                                              : dsparse::CenterMode::CameraMedian);
    if (_auto_center && center != _center_mode) {
        _center_mode = center;
        repivot = true;
    }
    // A new dataset is framed about the centre by the caller.
    if (repivot && !first) pivot_on_center();
}

void ViewportPanel::reset_view() {
    _cam = _home;
    std::fill(_wheel_left, _wheel_left + 6, 0.0f);
    _dirty = true;
}

void ViewportPanel::recenter_at(const float p[3]) {
    // viewer.html recenterAt: lateral pan keeps the view orientation; the
    // point becomes the orbit pivot.
    float fwd[3];
    _cam.axis_forward(fwd);
    float rel[3] = {p[0] - _cam.pos[0], p[1] - _cam.pos[1],
                    p[2] - _cam.pos[2]};
    float d = rel[0]*fwd[0] + rel[1]*fwd[1] + rel[2]*fwd[2];
    if (d > 0.0f) {
        for (int i = 0; i < 3; i++)
            _cam.pos[i] += rel[i] - d * fwd[i];
    } else {
        float up[3], eye[3] = {_cam.pos[0], _cam.pos[1], _cam.pos[2]};
        _cam.axis_up(up);
        _cam.look_at(eye, p, up);
    }
    for (int i = 0; i < 3; i++) _cam.target[i] = p[i];
    _dirty = true;
}

const char* ViewportPanel::camera_model_name() const {
    return kViewerCameraModels[_cam_model].name;
}
const char* ViewportPanel::camera_model_label(int model) {
    return kViewerCameraModels[std::clamp(model, 0, 4)].label->get();
}
float ViewportPanel::fov_min() const { return kViewerCameraModels[_cam_model].fov_min; }
float ViewportPanel::fov_max() const { return kViewerCameraModels[_cam_model].fov_max; }

void ViewportPanel::compute_intrinsics(int W, int H, float& fx, float& fy) const {
    const char* model = camera_model_name();
    if (!std::strcmp(model, "EQUIRECTANGULAR")) {
        // Full 360x180 panorama across the image (viewer.html
        // sendRenderRequest): fx = w/2pi, fy = h/pi.
        fx = (float)W / (2.0f * 3.14159265358979f);
        fy = (float)H / 3.14159265358979f;
    } else {
        fov_to_intrinsics(_fov_deg[_cam_model], W, model, fx, fy);
    }
    if (_ortho) {
        fx /= std::max(nav_dist(), 1e-6f);
        fy /= std::max(nav_dist(), 1e-6f);
    }
}

void ViewportPanel::render_c2w(float out[12]) const {
    _cam.c2w(out);
}

void ViewportPanel::set_ortho(bool on) {
    if (on && !_ortho) {
        _previous_cam_model = _cam_model;
        _cam_model = 4;
    } else if (!on && _ortho) {
        _cam_model = _previous_cam_model == 4 ? 0 : _previous_cam_model;
    }
    _ortho = on;
    _ortho_auto = false;
    _dirty = true;
}

void ViewportPanel::snap_view(int axis, bool negative) {
    axis = std::clamp(axis, 0, 2);
    const float dist = std::max(nav_dist(), 1e-6f);
    float dir[3] = {0, 0, 0};
    dir[axis] = negative ? -1.0f : 1.0f;
    const float eye[3] = {_cam.target[0] + dir[0] * dist,
                          _cam.target[1] + dir[1] * dist,
                          _cam.target[2] + dir[2] * dist};
    // Looking straight down +Z has no up left in +Z; +Y is what a plan view
    // puts at the top of the page.
    const float up_z[3] = {0, 0, 1}, up_y[3] = {0, 1, 0};
    NavCamera to = _cam;
    const float tgt[3] = {_cam.target[0], _cam.target[1], _cam.target[2]};
    to.look_at(eye, tgt, axis == 2 ? up_y : up_z);
    std::memcpy(_anim_from, _cam.rot, sizeof _anim_from);
    std::memcpy(_anim_to, to.rot, sizeof _anim_to);
    _anim = true;
    _anim_t0 = ImGui::GetTime();
    set_ortho(true);
    _ortho_auto = true;
    _dirty = true;
}

void ViewportPanel::carry_view(const float d[12]) {
    auto carry = [&](NavCamera& cam) {
        float fwd[3];
        cam.axis_forward(fwd);
        float pos[3], tgt[3];
        for (int r = 0; r < 3; r++) {
            pos[r] = d[r*4]*cam.pos[0] + d[r*4+1]*cam.pos[1] + d[r*4+2]*cam.pos[2] + d[r*4+3];
            tgt[r] = d[r*4]*cam.target[0] + d[r*4+1]*cam.target[1] +
                     d[r*4+2]*cam.target[2] + d[r*4+3];
        }
        // The pivot can sit off the optical axis after a pan; what is looked
        // AT is the point straight ahead at the pivot's distance.
        const float scale = std::sqrt(d[0]*d[0] + d[4]*d[4] + d[8]*d[8]);
        float dist = 0.0f;
        for (int k = 0; k < 3; k++) dist += (cam.target[k] - cam.pos[k]) * fwd[k];
        dist = std::max(std::fabs(dist), 1e-6f) * scale;
        float f2[3], ahead[3];
        for (int r = 0; r < 3; r++)
            f2[r] = (d[r*4]*fwd[0] + d[r*4+1]*fwd[1] + d[r*4+2]*fwd[2]) / scale;
        for (int k = 0; k < 3; k++) ahead[k] = pos[k] + f2[k] * dist;
        const float up_z[3] = {0, 0, 1}, up_y[3] = {0, 1, 0};
        cam.look_at(pos, ahead, std::fabs(f2[2]) > 0.999f ? up_y : up_z);
        for (int k = 0; k < 3; k++) cam.target[k] = tgt[k];
    };
    carry(_cam);
    carry(_home);
    _anim = false;
    _dirty = true;
}

void ViewportPanel::frame_view(const float centre[3], float radius) {
    if (!(radius > 0.0f) || !std::isfinite(radius)) return;
    // The narrower half-angle of the view, kept sane for the wide lenses.
    constexpr float kDeg = 3.14159265f / 180.0f;
    const float aspect = _img_w > 1.0f && _img_h > 1.0f ? _img_h / _img_w : 0.5625f;
    const float hx = 0.5f * std::min(_fov_deg[_cam_model] > 0.0f ? _fov_deg[_cam_model] : 90.0f,
                                     170.0f) * kDeg;
    const float hy = std::atan(std::tan(hx) * aspect);
    const float a = std::clamp(std::min(hx, hy), 5.0f * kDeg, 60.0f * kDeg);
    for (int i = 0; i < 3; i++) {
        _frame_from[i] = _cam.target[i];
        _frame_to[i] = centre[i];
    }
    _frame_from[3] = std::max(nav_dist(), 1e-6f);
    _frame_to[3] = radius / std::sin(a) * 1.1f;
    _frame_anim = true;
    _frame_t0 = ImGui::GetTime();
    _anim = false;
    _dirty = true;
}

void ViewportPanel::animate_view(double now) {
    if (_glide) animate_glide(now);
    if (_frame_anim) {
        float t = (float)std::clamp((now - _frame_t0) / (kSnapSeconds * 1.5), 0.0, 1.0);
        t = t * t * (3.0f - 2.0f * t);
        float fwd[3];
        _cam.axis_forward(fwd);
        const float d = _frame_from[3] * std::pow(_frame_to[3] / _frame_from[3], t);
        for (int i = 0; i < 3; i++) {
            _cam.target[i] = _frame_from[i] + (_frame_to[i] - _frame_from[i]) * t;
            _cam.pos[i] = _cam.target[i] - fwd[i] * d;
        }
        _dirty = true;
        if (t >= 1.0f) _frame_anim = false;
    }
    if (!_anim) return;
    float t = (float)std::clamp((now - _anim_t0) / kSnapSeconds, 0.0, 1.0);
    t = t * t * (3.0f - 2.0f * t);
    const float dist = std::max(nav_dist(), 1e-6f);
    quat_slerp(_anim_from, _anim_to, t, _cam.rot);
    float back[3];
    _cam.axis_forward(back);
    for (int i = 0; i < 3; i++) _cam.pos[i] = _cam.target[i] - back[i] * dist;
    _dirty = true;
    if (t >= 1.0f) _anim = false;
}

void ViewportPanel::animate_glide(double now) {
    // Anything else that moved the camera meanwhile wins over the glide.
    if (!same_pose(_cam, _glide_last)) {
        _glide = false;
        return;
    }
    float t = (float)std::clamp((now - _glide_t0) / kGlideSeconds, 0.0, 1.0);
    if (t >= 1.0f) {
        std::memcpy(_cam.pos, _glide_to.pos, sizeof _cam.pos);
        std::memcpy(_cam.rot, _glide_to.rot, sizeof _cam.rot);
        std::memcpy(_cam.target, _glide_to.target, sizeof _cam.target);
        _glide = false;
        _dirty = true;
        return;
    }
    t = t * t * (3.0f - 2.0f * t);
    float of[3], ot[3];
    eye_offset(_glide_from, of);
    eye_offset(_glide_to, ot);
    // The offset's length goes geometrically, so a long way in is not a lunge.
    const float lf = std::sqrt(of[0]*of[0] + of[1]*of[1] + of[2]*of[2]);
    const float lt = std::sqrt(ot[0]*ot[0] + ot[1]*ot[1] + ot[2]*ot[2]);
    float off[3];
    for (int k = 0; k < 3; k++) off[k] = of[k] + (ot[k] - of[k]) * t;
    const float lo = std::sqrt(off[0]*off[0] + off[1]*off[1] + off[2]*off[2]);
    if (lf > 1e-9f && lt > 1e-9f && lo > 1e-9f) {
        const float want = lf * std::pow(lt / lf, t);
        for (float& v : off) v *= want / lo;
    }
    quat_slerp(_glide_from.rot, _glide_to.rot, t, _cam.rot);
    for (int k = 0; k < 3; k++)
        _cam.target[k] = _glide_from.target[k] + (_glide_to.target[k] - _glide_from.target[k]) * t;
    float m[12];
    _cam.c2w(m);
    for (int r = 0; r < 3; r++)
        _cam.pos[r] = _cam.target[r] + m[r*4+0]*off[0] + m[r*4+1]*off[1] + m[r*4+2]*off[2];
    _glide_last = _cam;
    _dirty = true;
}

float ViewportPanel::nav_dist() const {
    float dx = _cam.pos[0] - _cam.target[0];
    float dy = _cam.pos[1] - _cam.target[1];
    float dz = _cam.pos[2] - _cam.target[2];
    return std::sqrt(dx*dx + dy*dy + dz*dz);
}

void ViewportPanel::set_model_transform(const float a[12]) {
    // Called every frame by the owner; a render costs too much to submit one
    // for a placement that has not moved.
    if (std::memcmp(_m2s_owner, a, sizeof _m2s_owner) == 0) return;
    for (int i = 0; i < 12; i++) _m2s_owner[i] = a[i];
    rebuild_m2s();
    _dirty = true;
}

// owner placement, then the levelling correction (R_align transposed when
// the parsers' up guess is switched off), then whatever placement is being
// edited -- innermost, so it happens in the model's own frame.
void ViewportPanel::rebuild_m2s() {
    const float* o = _m2s_owner;
    const bool corr = !_level_cameras && !_align_identity;
    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 3; c++) {
            float v = 0.0f;
            if (corr)
                for (int k = 0; k < 3; k++) v += o[r*4+k] * _align[c*3+k];
            else
                v = o[r*4+c];
            _m2s_base[r*4+c] = v;
        }
        _m2s_base[r*4+3] = o[r*4+3];
    }
    compose_3x4(_m2s_base, _m2s_edit, _m2s);
    _m2s_scale = std::sqrt(_m2s[0]*_m2s[0] + _m2s[4]*_m2s[4] + _m2s[8]*_m2s[8]);
    if (!(_m2s_scale > 1e-20f)) _m2s_scale = 1.0f;
    static const float kI[12] = {1,0,0,0, 0,1,0,0, 0,0,1,0};
    _m2s_identity = std::memcmp(_m2s, kI, sizeof kI) == 0;
}

void ViewportPanel::set_edit_transform(const float a[12]) {
    if (std::memcmp(_m2s_edit, a, sizeof _m2s_edit) == 0) return;
    std::memcpy(_m2s_edit, a, sizeof _m2s_edit);
    rebuild_m2s();
    // A model being dragged is a camera being moved as far as the render's
    // cost goes, so it gets the same half-resolution frames.
    _last_move = ImGui::GetTime();
    _dirty = true;
}

void ViewportPanel::base_transform(float out[12]) const {
    std::memcpy(out, _m2s_base, sizeof _m2s_base);
}

void ViewportPanel::set_nav_up(const float up[3]) {
    const float n = std::sqrt(up[0]*up[0] + up[1]*up[1] + up[2]*up[2]);
    if (!(n > 1e-12f)) return;
    const float u[3] = {up[0] / n, up[1] / n, up[2] / n};
    const float* was = _cam.world_up;
    if (u[0]*was[0] + u[1]*was[1] + u[2]*was[2] > 0.99999f) return;
    for (NavCamera* c : {&_cam, &_home}) {
        for (int k = 0; k < 3; k++) c->world_up[k] = u[k];
        // What these modes keep level; the others roll where the user put them.
        if (c->mode == NavCamera::Turntable || c->mode == NavCamera::Fps) c->level_roll();
    }
    _dirty = true;
}

void ViewportPanel::set_model_up(const double up[3]) {
    float u[3];
    for (int k = 0; k < 3; k++)
        u[k] = (float)(_m2s[k*4] * up[0] + _m2s[k*4+1] * up[1] + _m2s[k*4+2] * up[2]);
    const bool at_home = same_pose(_cam, _home);
    set_nav_up(u);
    if (at_home) reset_pose(_home_dist);
}

void ViewportPanel::move_view(const float S[12]) {
    _cam.transform(S);
    _home.transform(S);
    _dirty = true;
}

void ViewportPanel::set_level_cameras(bool on) {
    if (_level_cameras == on) return;
    _level_cameras = on;
    rebuild_m2s();
    _dirty = true;
}

void ViewportPanel::levelling_undone(float out[12]) const {
    const bool undone = !_level_cameras && !_align_identity;
    for (int r = 0; r < 3; r++) {
        for (int c = 0; c < 3; c++) out[r*4+c] = undone ? _align[c*3+r] : r == c ? 1.0f : 0.0f;
        out[r*4+3] = 0.0f;
    }
}

void ViewportPanel::adopt_gauge(const ParsedDataset& ds, bool first) {
    for (int k = 0; k < 9; k++) _align[k] = ds.normalized_rotation[k];
    _align_identity = true;
    for (int r = 0; r < 3 && _align_identity; r++)
        for (int c = 0; c < 3; c++)
            if (std::fabs(_align[r*3+c] - (r == c ? 1.0f : 0.0f)) > 1e-6f) {
                _align_identity = false;
                break;
            }
    _gauge_metric = ds.gauge_metric;
    _scene_scale = ds.train_frame_scale > 0 ? ds.train_frame_scale : 1.0f;
    // A model whose orientation was measured, or placed by hand in the
    // editor, does not want the guess on top of it.
    if (first) _level_cameras = !ds.gauge_oriented && !ds.edited_in_place;
    rebuild_m2s();
    _dirty = true;
}

// Both backends pick the cell from the same rule: a power of ten a little
// under the view distance, measured in model units (PreviewRenderer.cpp
// ensure_grid, Visualizer.cu _viewer_build_grid).
float ViewportPanel::grid_cell() const {
    const float d = nav_dist() / _m2s_scale * _scene_scale;
    return std::pow(10.0f, std::floor(std::log10(std::max(d, 1e-6f) * 0.5f)));
}

// The same rule over the BASE frame: a grid the model is placed against must
// not rescale because the model did.
float ViewportPanel::world_grid_cell() const {
    const float bs = std::sqrt(_m2s_base[0]*_m2s_base[0] + _m2s_base[4]*_m2s_base[4] +
                               _m2s_base[8]*_m2s_base[8]);
    const float d = nav_dist() / std::max(bs, 1e-20f) * _scene_scale;
    return std::pow(10.0f, std::floor(std::log10(std::max(d, 1e-6f) * 0.5f)));
}

bool ViewportPanel::external_grid() const {
    return _interactor && _interactor->draws_world_grid();
}

// Shared -> model: R^T (x - t) / s, with the 3x3 written as s*R.
void ViewportPanel::model_point(const float shared[3], float out[3]) const {
    if (_m2s_identity) {
        for (int i = 0; i < 3; i++) out[i] = shared[i];
        return;
    }
    const float inv = 1.0f / (_m2s_scale * _m2s_scale);
    float e[3] = {shared[0] - _m2s[3], shared[1] - _m2s[7], shared[2] - _m2s[11]};
    for (int r = 0; r < 3; r++)
        out[r] = inv * (_m2s[0*4+r]*e[0] + _m2s[1*4+r]*e[1] + _m2s[2*4+r]*e[2]);
}

void ViewportPanel::shared_point(const float model[3], float out[3]) const {
    if (_m2s_identity) {
        for (int i = 0; i < 3; i++) out[i] = model[i];
        return;
    }
    for (int r = 0; r < 3; r++)
        out[r] = _m2s[r*4+0]*model[0] + _m2s[r*4+1]*model[1] +
                 _m2s[r*4+2]*model[2] + _m2s[r*4+3];
}

void ViewportPanel::model_c2w(float out[12]) const {
    render_c2w(out);
    if (_m2s_identity) return;
    const float s = _m2s_scale;
    float m[12];
    std::memcpy(m, out, sizeof m);
    // Rotation by R^T (orthonormal, so the basis stays a rotation); position
    // through the full inverse similarity.
    for (int r = 0; r < 3; r++)
        for (int c = 0; c < 3; c++) {
            float v = 0.0f;
            for (int k = 0; k < 3; k++) v += _m2s[k*4+r] * m[k*4+c];
            out[r*4 + c] = v / s;
        }
    float p[3] = {m[3], m[7], m[11]}, q[3];
    model_point(p, q);
    out[3] = q[0]; out[7] = q[1]; out[11] = q[2];
}

void ViewportPanel::build_request(ViewRequest& q, int W, int H) const {
    if (_scene_options) {
        q.primitive = kViewerPrimitives[_primitive_idx];
        q.sh_degree = _sh_degree;
        q.sb_lobes = _sb_lobes;
    }
    model_c2w(q.c2w);
    compute_intrinsics(W, H, q.fx, q.fy);
    if (_ortho) { q.fx *= _m2s_scale; q.fy *= _m2s_scale; }
    q.cx = 0.5f * (float)W;
    q.cy = 0.5f * (float)H;
    q.W = W;
    q.H = H;
    q.model = camera_model_name();
    q.key = _buffer_keys.empty() ? "rgb" : _buffer_keys[_buffer_idx];
    q.show_cams = _show_cams && _has_cameras;
    q.show_grid = _show_grid && !external_grid();
    q.show_roi = _show_roi && _roi_engine != nullptr;
    q.grid_dist = nav_dist() / _m2s_scale;
    model_point(_cam.target, q.grid_target);
    q.cam_size_scale = _frustum_scale;
    if (background_options()) background_request(q);
}

// Rows from the model (the request's frame) into the picture's: the shared
// axes and heading, then the kernel's frame (+Z up, the middle column +X).
void ViewportPanel::background_request(ViewRequest& q) const {
    q.bg_mode = _bg_mode;
    for (int k = 0; k < 3; k++) q.bg_color[k] = _bg_color[k];
    if (_bg_mode != 2) return;
    q.bg_picture = _bg_picture;
    double up[3], rows[9];
    for (int k = 0; k < 3; k++)
        up[k] = (_m2s[k] * _cam.world_up[0] + _m2s[4 + k] * _cam.world_up[1] +
                 _m2s[8 + k] * _cam.world_up[2]) / _m2s_scale;
    const int axes = _bg_axes >= 0 ? _bg_axes : _bg_named_axes;
    gui::render::panorama_rows((gui::render::PanoramaAxes)axes, up, _bg_heading, rows);
    for (int k = 0; k < 3; k++) {
        q.bg_rot[k] = (float)rows[6 + k];
        q.bg_rot[3 + k] = (float)-rows[k];
        q.bg_rot[6 + k] = (float)rows[3 + k];
    }
}

void ViewportPanel::load_background_picture() {
    _bg_picture = nullptr;
    _bg_error.clear();
    if (_bg_image.empty()) return;
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    ckpt::SkyImageFrame frame = ckpt::SkyImageFrame::Other;
    _bg_error = gui::render::load_panorama(_bg_image, (int)colorspace::Transfer::Srgb, rgb, w, h,
                                           &frame);
    _bg_named_axes = (int)gui::render::detected_axes(frame);
    if (!_bg_error.empty()) return;
    // Past 16384 wide the viewport cannot show the detail; 4 bytes a texel of VRAM.
    while (w > 16384) gui::render::halve(rgb, w, h);
    auto pic = std::make_shared<ViewerBackgroundPicture>();
    pic->w = w;
    pic->h = h;
    pic->rgba.resize((size_t)w * h);
    for (size_t i = 0; i < pic->rgba.size(); i++)
        pic->rgba[i] = (uint32_t)rgb[3 * i] | (uint32_t)rgb[3 * i + 1] << 8 |
                       (uint32_t)rgb[3 * i + 2] << 16 | 0xff000000u;
    static std::atomic<uint64_t> next_key{0};
    pic->key = ++next_key;
    _bg_picture = std::move(pic);
}

// The grid's cell size, as the control row shows it; "" with the grid off.
std::string ViewportPanel::grid_legend() const {
    if (!_show_grid) return {};
    const float c = external_grid() ? world_grid_cell() : grid_cell();
    char buf[32];
    if (_gauge_metric) {
        // Symbols, not words: km/m/cm/mm read the same in every language.
        const char* unit = c >= 1000.0f ? "km" : c >= 1.0f ? "m"
                           : c >= 0.01f ? "cm" : "mm";
        const float mul = c >= 1000.0f ? 1e-3f : c >= 1.0f ? 1.0f
                          : c >= 0.01f ? 100.0f : 1000.0f;
        snprintf(buf, sizeof buf, "%g %s", (double)(c * mul), unit);
    } else {
        snprintf(buf, sizeof buf, "%g", (double)c);
    }
    return spirula::i18n::format(
        _gauge_metric ? spirula::i18n::msg::gui::overlay_grid_metric
                      : spirula::i18n::msg::gui::overlay_grid_relative,
        {std::string(buf)});
}

// Row-major world-to-view for the GL preview (inverse of the camera c2w).
void ViewportPanel::view_matrix(float out[16]) const {
    float m[12];
    model_c2w(m);
    // c2w columns are the view axes; view = [R^T | -R^T pos].
    for (int r = 0; r < 3; r++) {
        float ax = m[0*4 + r], ay = m[1*4 + r], az = m[2*4 + r];
        out[r*4 + 0] = ax;
        out[r*4 + 1] = ay;
        out[r*4 + 2] = az;
        out[r*4 + 3] = -(ax*m[3] + ay*m[7] + az*m[11]);
    }
    out[12] = out[13] = out[14] = 0;
    out[15] = 1;
}

// The same pose in the CV convention a selection projects through: the c2w
// columns are the GL view axes, and CV is (x, -y, -z) of them.
static void cv_w2c(const float m[12], float w2c[12], float eye[3]) {
    const float sign[3] = {1.0f, -1.0f, -1.0f};
    for (int r = 0; r < 3; r++) {
        float t = 0.0f;
        for (int c = 0; c < 3; c++) {
            const float v = sign[r] * m[c * 4 + r];
            w2c[r * 4 + c] = v;
            t += v * m[c * 4 + 3];
        }
        w2c[r * 4 + 3] = -t;
    }
    eye[0] = m[3];
    eye[1] = m[7];
    eye[2] = m[11];
}

void ViewportPanel::view_camera(int W, int H, float w2c[12], float& fx,
                                float& fy, int& camera_model,
                                float eye[3]) const {
    float m[12];
    model_c2w(m);
    cv_w2c(m, w2c, eye);
    compute_intrinsics(W, H, fx, fy);
    if (_ortho) { fx *= _m2s_scale; fy *= _m2s_scale; }
    camera_model = _cam_model;
}

void ViewportPanel::nav_camera(int W, int H, float w2c[12], float& fx,
                               float& fy, int& camera_model,
                               float eye[3]) const {
    float m[12];
    render_c2w(m);
    cv_w2c(m, w2c, eye);
    compute_intrinsics(W, H, fx, fy);
    camera_model = _cam_model;
}

void ViewportPanel::nav_pose(float c2w[12], float target[3]) const {
    _cam.c2w(c2w);
    for (int i = 0; i < 3; i++) target[i] = _cam.target[i];
}

void ViewportPanel::set_nav_pose(const float c2w[12], const float target[3]) {
    const float eye[3] = {c2w[3], c2w[7], c2w[11]};
    // Column 1 is up and column 2 points back, OpenGL axes.
    const float up[3] = {c2w[1], c2w[5], c2w[9]};
    const float ahead[3] = {eye[0] - c2w[2], eye[1] - c2w[6], eye[2] - c2w[10]};
    _cam.look_at(eye, ahead, up);
    for (int i = 0; i < 3; i++) _cam.target[i] = target[i];
    _anim = false;
    if (_ortho) set_ortho(false);
    _dirty = true;
}

void ViewportPanel::set_view_lens(int model, float fov_deg) {
    model = std::clamp(model, 0, 4);
    _previous_cam_model = model == 4 ? 0 : model;
    _ortho = model == 4;
    _ortho_auto = false;
    _cam_model = model;
    if (fov_max() > 0) _fov_deg[model] = std::clamp(fov_deg, fov_min(), fov_max());
    _dirty = true;
}

void ViewportPanel::request_pick(float u, float v) {
    _tool_pick = true;
    _tool_pick_done = false;
    _tool_pick_uv[0] = u;
    _tool_pick_uv[1] = v;
    _dirty = true;
}

bool ViewportPanel::take_pick(float out[3], bool& hit) {
    if (!_tool_pick_done) return false;
    _tool_pick_done = false;
    hit = _tool_pick_hit;
    for (int i = 0; i < 3; i++) out[i] = _tool_pick_at[i];
    return true;
}

std::string ViewportPanel::primitive() const {
    return _scene_options ? kViewerPrimitives[_primitive_idx] : "";
}

void ViewportPanel::edit_transform(float out[12]) const {
    std::memcpy(out, _m2s_edit, sizeof _m2s_edit);
}

void ViewportPanel::model_to_shared(float out[12]) const {
    std::memcpy(out, _m2s, sizeof _m2s);
}

void ViewportPanel::image_rect(float& x, float& y, float& w, float& h) const {
    x = _img_x;
    y = _img_y;
    w = _img_w;
    h = _img_h;
}


// ---------------------------------------------------------------------------
// Attach / detach
// ---------------------------------------------------------------------------

void ViewportPanel::attach_preview(spirula::TrainerSession& session) {
    detach();
    _has_cameras = true;
    if (!_preview.build(session)) {
        _last_error = "preview renderer unavailable (OpenGL 3.2 required)";
        return;
    }
    maybe_frame(session);
    _last_error.clear();
    _mode = Mode::Preview;
}

void ViewportPanel::attach_preview_data(const ParsedDataset& ds,
                                       const PostSplitCameras& post,
                                       const std::string& key, float radius,
                                       bool with_cameras,
                                       const uint8_t* cam_selected,
                                       const float* cam_rgb) {
    const bool first = key != _framed_key;
    detach();
    _has_cameras = with_cameras;
    // Frusta on by default when there are any: watching a reconstruction is
    // watching the cameras find their places. Only on the first attach, so a
    // refresh does not undo the switch.
    if (first) _show_cams = with_cameras;
    if (!_preview.build(ds, post, cam_selected, cam_rgb)) {
        _last_error = "preview renderer unavailable (OpenGL 3.2 required)";
        return;
    }
    // A live model is renormalized on its own cameras at every snapshot and
    // re-gauged at the end: the pivot follows the centre to stay on the subject.
    // Not the scale, which jumps where 2 cameras are framed by points, 3 by baseline.
    const bool reframed = !first && _centers_known && ds.train_to_normalized != _preview_frame;
    _preview_frame = ds.train_to_normalized;
    float was[3];
    center_shared(was);
    {
        const dsparse::CenterTable centers = dsparse::scene_centers(ds);
        set_centers(&centers, ds.num_cameras > 0);
    }
    adopt_gauge(ds, first);
    if (reframed) {
        float now[3];
        center_shared(now);
        const float S[12] = {1, 0, 0, now[0] - was[0], 0, 1, 0, now[1] - was[1],
                             0, 0, 1, now[2] - was[2]};
        move_view(S);
    }
    // A live reconstruction refreshes under one key; its mode follows it.
    follow_navigation_hint(ds, first);
    if (first) {
        _framed_key = key;
        reset_pose(radius);
    }
    _last_error.clear();
    _mode = Mode::Preview;
}

void ViewportPanel::enable_scene_options(
    const std::string& primitive, int sh_degree_max, int sb_lobes_max,
    const std::string& gamut, int transfer, bool linear,
    std::function<void(const char*, int, bool)> apply_color_space,
    std::function<void()> on_primitive_changed) {
    _scene_options = true;
    _primitive_idx = 0;
    for (int i = 0; i < kNumViewerPrimitives; i++)
        if (primitive == kViewerPrimitives[i]) _primitive_idx = i;
    _sh_degree_max = std::max(0, sh_degree_max);
    // Every band the file carries, which for a slider capped at that same
    // number is simply its top end -- no separate "automatic" entry needed.
    _sh_degree = _sh_degree_max;
    _sb_lobes_max = std::max(0, sb_lobes_max);
    _sb_lobes = _sb_lobes_max;
    _gamut_idx = 0;
    for (int i = 0; i < kNumViewerGamuts; i++)
        if (gamut == kViewerGamuts[i]) _gamut_idx = i;
    _transfer_idx = transfer;
    _linear_color = linear;
    _apply_color_space = std::move(apply_color_space);
    _on_primitive_changed = std::move(on_primitive_changed);
    if (_mode == Mode::Engine || _mode == Mode::Hardware) refresh_buffer_keys();
}

void ViewportPanel::refresh_buffer_keys() {
    const std::string selected =
        _buffer_keys.empty() ? "rgb" : _buffer_keys[_buffer_idx];
    if (_mode == Mode::Hardware) {
        // The compute view's list, less what has no OpenGL equivalent.
        _buffer_keys.clear();
        HardwareSplatRenderer::Buffer buffer;
        for (const auto& key : viewer_buffer_keys(_hardware_cfg, primitive()))
            if (HardwareSplatRenderer::buffer(key, buffer)) _buffer_keys.push_back(key);
    } else {
        _buffer_keys = _worker.buffer_keys(primitive());
    }
    const auto it = std::find(_buffer_keys.begin(), _buffer_keys.end(), selected);
    _buffer_idx = it != _buffer_keys.end() ? (int)(it - _buffer_keys.begin()) : 0;
}

void ViewportPanel::attach_preview_mesh(const meshing::MeshData& mesh,
                                        const float to_normalized[12],
                                        const std::string& key, float radius) {
    detach();
    _has_cameras = false;
    _show_cams = false;
    if (!_preview.build(mesh, to_normalized)) {
        _last_error = "preview renderer unavailable (OpenGL 3.2 required)";
        return;
    }
    {
        double A[12];
        for (int i = 0; i < 12; i++) A[i] = to_normalized ? to_normalized[i] : (i % 5 == 0);
        const dsparse::CenterTable centers = dsparse::scene_centers(
            nullptr, 0, mesh.V.empty() ? nullptr : mesh.V[0].data(),
            (int64_t)mesh.V.size(), 3, A);
        set_centers(&centers, false);
    }
    if (key != _framed_key) {
        _framed_key = key;
        _cam.mode = NavCamera::Turntable;
        reset_pose(radius);
    }
    _last_error.clear();
    _mode = Mode::Preview;
}

void ViewportPanel::set_region_overlay(std::shared_ptr<const spirula::RegionOverlay> engine,
                                       std::shared_ptr<const spirula::RegionOverlay> preview,
                                       std::shared_ptr<const std::vector<uint8_t>> points_inside) {
    _roi_engine = std::move(engine);
    _roi_preview = std::move(preview);
    _roi_points_inside = std::move(points_inside);
    if (_mode == Mode::Engine) _worker.set_region_overlay(_roi_engine);
    _dirty = true;
}

void ViewportPanel::attach(spirula::TrainerSession& session) {
    detach();
    _worker.start(session.make_viewer_config(), session.make_viewer_hooks());
    _worker.set_region_overlay(_roi_engine);
    refresh_buffer_keys();
    _has_cameras = session.ds.num_cameras > 0;
    maybe_frame(session);
    _pending = 0;
    _last_error.clear();
    _mode = Mode::Engine;
}

void ViewportPanel::attach_scene(const ViewerRenderConfig& cfg,
                                 const ViewerHooks& hooks,
                                 const std::string& key, float radius) {
    detach();
    _worker.start(cfg, hooks);
    refresh_buffer_keys();
    _has_cameras = false;
    _show_cams = false;
    set_centers(&cfg.centers, cfg.center_cameras);
    // A file, not a dataset: nothing rotated it and nothing says what a unit
    // is, but its own scale still sets what the grid's cell measures.
    _align_identity = true;
    _gauge_metric = false;
    _scene_scale = cfg.train_frame_scale > 0 ? cfg.train_frame_scale : 1.0f;
    rebuild_m2s();
    if (key != _framed_key) {
        _framed_key = key;
        _cam.mode = NavCamera::Turntable;
        reset_pose(radius);
    }
    _pending = 0;
    _last_error.clear();
    _mode = Mode::Engine;
}

void ViewportPanel::attach_hardware(const ViewerRenderConfig& cfg,
        const std::string& path, const std::string& key, const float center[3], float unit) {
    detach();
    _hardware_path = path;
    std::copy(center, center + 3, _hardware_center);
    _hardware_unit = unit;
    _hardware_cfg = cfg;
    _has_cameras = false; _show_cams = false;
    set_centers(&cfg.centers, cfg.center_cameras);
    _align_identity = true; _gauge_metric = false;
    _scene_scale = unit; rebuild_m2s();
    if (key != _framed_key) { _framed_key = key; reset_pose(1); }
    _last_error.clear(); _mode = Mode::Hardware;
    refresh_buffer_keys();
}

void ViewportPanel::attach_splat_preview(const spirula::SplatCloud& sample, const std::string& key,
                                        const float center[3], float unit) {
    ViewerRenderConfig cfg;
    _preview.destroy_gl();
    attach_hardware(cfg, {}, key, center, unit);
    _primitive_idx = 0;
    for (int i = 0; i < kNumViewerPrimitives; ++i)
        if (sample.primitive == kViewerPrimitives[i]) _primitive_idx = i;
    try {
        _hardware.load({}, center, unit, &sample);
    } catch (...) {
        detach();
        throw;
    }
}

void ViewportPanel::detach() {
    if (_mode == Mode::Hardware) _hardware.destroy();
    _hardware_path.clear();
    set_wipe();
    _preview_tex = 0;
    _scene_options = false;
    _apply_color_space = nullptr;
    _on_primitive_changed = nullptr;
    if (_mode == Mode::Engine) _worker.stop();
    _pending = 0;
    _refining = false;
    _shot_done = nullptr;
    _shot_inflight = false;
    _mode = Mode::None;
}

void ViewportPanel::destroy_gl() {
    _hardware.destroy();
    _preview.destroy_gl();
    _preview_tex = 0;
    if (_tex) {
        GLuint t = (GLuint)_tex;
        glDeleteTextures(1, &t);
        _tex = 0;
    }
}

void ViewportPanel::upload(const ViewResult& res) {
    if (!_tex) {
        GLuint t = 0;
        glGenTextures(1, &t);
        _tex = t;
        glBindTexture(GL_TEXTURE_2D, (GLuint)_tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    glBindTexture(GL_TEXTURE_2D, (GLuint)_tex);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, res.W, res.H, 0,
                 GL_RGB, GL_UNSIGNED_BYTE, res.rgb8.data());
    _tex_w = res.W;
    _tex_h = res.H;
}

// ---------------------------------------------------------------------------
// Input (browser-identical: viewer.html event wiring)
// ---------------------------------------------------------------------------

void ViewportPanel::handle_input(float /*item_h*/) {
    ImGuiIO& io = ImGui::GetIO();
    bool hovered = ImGui::IsItemHovered();
    const ImVec2 rmin = ImGui::GetItemRectMin();
    const ImVec2 rsz = ImGui::GetItemRectSize();
    _img_x = rmin.x;
    _img_y = rmin.y;
    _img_w = rsz.x;
    _img_h = rsz.y;

    // The gizmo sits on top of the image, so it answers first: a click on it
    // is neither a tool's nor the start of a drag on what is under it.
    if (gizmo_input(hovered)) hovered = false;
    animate_view(ImGui::GetTime());

    // A tool owns the left button for its whole lifetime, so that "does this
    // drag orbit or lasso?" is answered once rather than per feature.
    bool tool_owns_left = _wipe_splits && wipe_input(rmin, rsz);
    if (_interactor && !tool_owns_left) {
        ViewportInput in;
        in.hovered = hovered;
        in.x = io.MousePos.x - rmin.x;
        in.y = io.MousePos.y - rmin.y;
        in.W = (int)rsz.x;
        in.H = (int)rsz.y;
        in.down = !_giz_down && ImGui::IsMouseDown(ImGuiMouseButton_Left);
        in.clicked = !_giz_down && hovered &&
                     ImGui::IsMouseClicked(ImGuiMouseButton_Left);
        in.released = !_giz_down && ImGui::IsMouseReleased(ImGuiMouseButton_Left);
        in.right_clicked = hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Right);
        in.double_clicked = hovered &&
                            ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
        in.shift = io.KeyShift;
        in.ctrl = io.KeyCtrl;
        in.alt = io.KeyAlt;
        tool_owns_left = _interactor->on_viewport_input(in);
    }

    // Pointer (touch and trackpad gestures arrive as mouse + wheel events):
    //   LMB / MMB: orbit (turntable/trackball) or look (fps/fly)
    //   RMB, Shift+MMB, Shift+LMB: pan
    if (hovered && !_dragging) {
        for (int b : {ImGuiMouseButton_Left, ImGuiMouseButton_Right,
                      ImGuiMouseButton_Middle}) {
            if (b == ImGuiMouseButton_Left && tool_owns_left) continue;
            if (b == ImGuiMouseButton_Right && _interactor &&
                _interactor->owns_right_button())
                continue;
            if (ImGui::IsMouseClicked(b)) {
                _dragging = true;
                _drag_button = b;
                break;
            }
        }
    }
    if (_dragging) {
        if (!ImGui::IsMouseDown(_drag_button)) {
            _dragging = false;
        } else {
            float dx = io.MouseDelta.x, dy = io.MouseDelta.y;
            if (dx != 0 || dy != 0) {
                const bool modal = _interactor &&
                                   _interactor->owns_left_button();
                const bool is_pan = drag_pans(_drag_button, io.KeyShift, modal);
                if (spirula::env("NAV_DEBUG"))
                    std::fprintf(stderr,
                        "[nav] btn=%d pan=%d shift=%d d=(%.0f,%.0f) tgt=(%.3f,%.3f,%.3f) pos=(%.3f,%.3f,%.3f)\n",
                        _drag_button, (int)is_pan, (int)io.KeyShift, dx, dy,
                        _cam.target[0], _cam.target[1], _cam.target[2],
                        _cam.pos[0], _cam.pos[1], _cam.pos[2]);
                _frame_anim = false;
                if (is_pan) {
                    _cam.pan(dx, dy);
                    _travel = true;
                } else {
                    _cam.turn(dx, dy);
                    // An axis view is orthographic because it is an axis
                    // view; turned away from the axis it is a view again.
                    if (_ortho_auto) set_ortho(false);
                    _anim = false;
                }
                _dirty = true;
            }
        }
    }

    // Double-click = center the view on the 3D content under the cursor
    // (viewer.html pickRecenter). Recorded here as fractional image
    // coordinates; resolved by the mode-specific draw (preview: CPU point
    // pick, engine: depth readback on the next render).
    if (hovered && !tool_owns_left &&
        ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left)) {
        ImVec2 mn = ImGui::GetItemRectMin();
        ImVec2 sz = ImGui::GetItemRectSize();
        if (sz.x > 0 && sz.y > 0) {
            _dbl_u = (io.MousePos.x - mn.x) / sz.x;
            _dbl_v = (io.MousePos.y - mn.y) / sz.y;
            _dbl_pending = true;
            _dirty = true;
        }
    }

    // Keyboard: while the pointer is over the viewport or dragging. A tool
    // owns the letter keys -- they are its grammar -- so with one active the
    // camera keeps only what nothing competes for.
    const NavCamera::Keys keys = held_nav_keys(
        hovered || _dragging, !(_interactor && _interactor->blocks_fly_keys()));

    // Scroll = dolly (browser wheel deltaY is ~+-100 per notch, ImGui is
    // +-1 with the opposite sign convention). With a movement key held it is
    // the speed instead, the way a fly-through camera learns its pace.
    if (hovered && io.MouseWheel != 0.0f) {
        if (keys.any()) {
            _cam.step_speed(io.MouseWheel);
            _nav_edits++;
        } else {
            _frame_anim = false;
            const int w = std::max(1, (int)rsz.x), h = std::max(1, (int)rsz.y);
            float fx, fy;
            compute_intrinsics(w, h, fx, fy);
            const float u = ((io.MousePos.x - rmin.x) / rsz.x - 0.5f) * w / fx;
            const float v = ((io.MousePos.y - rmin.y) / rsz.y - 0.5f) * h / fy;
            if (_ortho) {
                // Moving forward changes nothing about an orthographic image, so
                // every mode zooms the way the orbiting ones do.
                const float old_dist = std::max(nav_dist(), 1e-6f);
                const float k = std::exp(-io.MouseWheel * 100.0f * 0.004f *
                                         _cam.speed() * 0.2f);
                for (int i = 0; i < 3; i++)
                    _cam.pos[i] = _cam.target[i] + (_cam.pos[i] - _cam.target[i]) * k;
                float right[3], up[3];
                _cam.axis_right(right);
                _cam.axis_up(up);
                const float scale = std::max(nav_dist(), 1e-6f) / old_dist;
                if (std::isfinite(u) && std::isfinite(v) && std::isfinite(scale))
                    cursor_zoom_ortho(_cam.pos, _cam.target, right, up, u, v, scale);
            } else {
                float old_pos[3] = {_cam.pos[0], _cam.pos[1], _cam.pos[2]};
                const float old_tgt[3] = {_cam.target[0], _cam.target[1], _cam.target[2]};
                _cam.dolly(-io.MouseWheel * 100.0f);
                _travel = true;
                float dcv[3], m[12], forward[3];
                if (std::isfinite(u) && std::isfinite(v) &&
                    viewer_pixel_ray(_cam_model, u, v, dcv)) {
                    _cam.c2w(m);
                    _cam.axis_forward(forward);
                    float ray[3];
                    for (int i = 0; i < 3; i++)
                        ray[i] = m[i*4] * dcv[0] - m[i*4+1] * dcv[1] - m[i*4+2] * dcv[2];
                    cursor_zoom_perspective(_cam.pos, _cam.target, old_pos, forward, ray);
                }
                // In first person and free fly, made over the next frames, braking as keys do.
                if (_cam.mode == NavCamera::Fps || _cam.mode == NavCamera::Fly)
                    for (int i = 0; i < 3; i++) {
                        _wheel_left[i] += _cam.pos[i] - old_pos[i];
                        _wheel_left[3 + i] += _cam.target[i] - old_tgt[i];
                        _cam.pos[i] = old_pos[i], _cam.target[i] = old_tgt[i];
                    }
            }
            _dirty = true;
        }
    }

    if (keys.any() && _cam.keyboard_tick(std::min(io.DeltaTime, 0.1f), keys))
        _dirty = true, _frame_anim = false, _travel = true;
    if (std::any_of(_wheel_left, _wheel_left + 6, [](float v) { return v != 0.0f; })) {
        const float k = std::abs(_wheel_left[0]) + std::abs(_wheel_left[1]) + std::abs(_wheel_left[2]) <
                                1e-4f * _cam.unit
                            ? 1.0f
                            : 1.0f - std::exp(-std::min(io.DeltaTime, 0.1f) / 0.08f);
        for (int i = 0; i < 3; i++) {
            _cam.pos[i] += k * _wheel_left[i], _cam.target[i] += k * _wheel_left[3 + i];
            _wheel_left[i] -= k * _wheel_left[i], _wheel_left[3 + i] -= k * _wheel_left[3 + i];
        }
        if (k == 1.0f) std::fill(_wheel_left, _wheel_left + 6, 0.0f);
        _dirty = true, _frame_anim = false, _travel = true;
    }
    // Alt+1..4 pick a navigation mode, on every screen that shows this view.
    if (const int m = pressed_nav_mode(hovered || _dragging); m >= 0) set_nav_mode(m);
    // The numeric-pad views every 3D package shares: 1 front, 3 right, 7 top,
    // Ctrl for the far side, 5 for perspective / orthographic.
    if (hovered && !io.WantTextInput && !io.KeyAlt && !io.KeyShift) {
        if (ImGui::IsKeyPressed(ImGuiKey_Keypad1, false)) snap_view(1, !io.KeyCtrl);
        if (ImGui::IsKeyPressed(ImGuiKey_Keypad3, false)) snap_view(0, io.KeyCtrl);
        if (ImGui::IsKeyPressed(ImGuiKey_Keypad7, false)) snap_view(2, io.KeyCtrl);
        if (ImGui::IsKeyPressed(ImGuiKey_Keypad5, false)) set_ortho(!_ortho);
        // And . for the selection, the way every 3D package has it.
        double c[3], r = 0.0;
        if (!io.KeyCtrl && ImGui::IsKeyPressed(ImGuiKey_KeypadDecimal, false) && _interactor &&
            _interactor->frame_bounds(c, r)) {
            const float cf[3] = {(float)c[0], (float)c[1], (float)c[2]};
            frame_view(cf, (float)r);
        }
    }
    if (hovered && !io.WantTextInput) {
        if (_views) g_view_keys_frame = ImGui::GetFrameCount();
        handle_view_keys();
    }

    // Gamepad: always active, like the browser's gamepadTick loop, unless a
    // tool has handed it to another view.
    if (!(_interactor && _interactor->owns_gamepad()) &&
        _cam.gamepad_tick(std::min(io.DeltaTime, 0.1f)))
        _dirty = true, _frame_anim = false, _travel = true;
    keep_in_volume();
}

// ---------------------------------------------------------------------------
// The navigation gizmo
// ---------------------------------------------------------------------------

// For a pointer with no middle button, and it works with a tool active --
// which is exactly when the left button is otherwise spoken for.

namespace {

struct GizmoLayout {
    ImVec2 c;            // ball centre
    float R = 0;         // ball radius
    float rb = 0;        // side-button radius
    ImVec2 btn[3];       // zoom, pan, projection
    bool shown = false;
};

GizmoLayout gizmo_layout(float x, float y, float w, float h) {
    GizmoLayout g;
    g.R = px(38.0f);
    g.rb = px(13.0f);
    const float m = px(10.0f);
    g.shown = w > 5.0f * g.R && h > 6.0f * g.R;
    g.c = ImVec2(x + w - g.R - m, y + g.R + m);
    for (int i = 0; i < 3; i++)
        g.btn[i] = ImVec2(x + w - m - g.rb,
                          g.c.y + g.R + m + g.rb + (float)i * (2.0f * g.rb + px(6.0f)));
    return g;
}

// Where axis `a` (0..5: +X +Y +Z -X -Y -Z) lands: x right, y down, z toward
// the viewer, in units of the ball radius.
void gizmo_axis(const NavCamera& cam, int a, float out[3]) {
    float r[3], u[3], f[3];
    cam.axis_right(r);
    cam.axis_up(u);
    cam.axis_forward(f);
    const int k = a % 3;
    const float sgn = a < 3 ? 1.0f : -1.0f;
    out[0] = sgn * r[k];
    out[1] = -sgn * u[k];
    out[2] = -sgn * f[k];
}

constexpr ImU32 kAxisCol[3] = {IM_COL32(250, 51, 79, 255),
                               IM_COL32(140, 219, 0, 255),
                               IM_COL32(41, 140, 250, 255)};

}  // namespace

bool ViewportPanel::gizmo_input(bool hovered_image) {
    const GizmoLayout g = gizmo_layout(_img_x, _img_y, _img_w, _img_h);
    if (!g.shown) {
        _giz_down = _giz_hover = false;
        _giz_hot = -1;
        return false;
    }
    ImGuiIO& io = ImGui::GetIO();
    const ImVec2 mp = io.MousePos;
    auto within = [&](const ImVec2& c, float r) {
        const float dx = mp.x - c.x, dy = mp.y - c.y;
        return dx * dx + dy * dy <= r * r;
    };

    if (!_giz_down) {
        _giz_hot = -1;
        _giz_hover = false;
        if (hovered_image || ImGui::IsWindowHovered()) {
            for (int i = 0; i < 3; i++)
                if (within(g.btn[i], g.rb)) _giz_hot = 6 + i;
            if (_giz_hot < 0 && within(g.c, g.R + px(6.0f))) {
                _giz_hover = true;
                // The bubble nearest the viewer wins where two overlap.
                float best_z = -2.0f;
                for (int a = 0; a < 6; a++) {
                    float v[3];
                    gizmo_axis(_cam, a, v);
                    const ImVec2 at(g.c.x + v[0] * g.R * 0.78f,
                                    g.c.y + v[1] * g.R * 0.78f);
                    if (within(at, px(a < 3 ? 10.0f : 8.0f)) && v[2] > best_z) {
                        best_z = v[2];
                        _giz_hot = a;
                    }
                }
            }
        }
        if ((_giz_hover || _giz_hot >= 0) &&
            ImGui::IsMouseClicked(ImGuiMouseButton_Left)) {
            _giz_down = true;
            _giz_dragged = false;
            _giz_button = _giz_hot >= 6 ? _giz_hot - 5 : 0;
            _giz_press[0] = mp.x;
            _giz_press[1] = mp.y;
        }
        return _giz_hover || _giz_hot >= 0;
    }

    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        if (!_giz_dragged) {
            if (_giz_button == 3) {
                set_ortho(!_ortho);
            } else if (_giz_button == 0 && _giz_hot >= 0 && _giz_hot < 6) {
                // Already looking along it: a second click is the far side.
                float v[3];
                gizmo_axis(_cam, _giz_hot, v);
                const bool facing = v[2] > 0.999f;
                snap_view(_giz_hot % 3, (_giz_hot >= 3) != facing);
            }
        }
        _giz_down = false;
        _giz_button = 0;
        return true;
    }
    const float ddx = mp.x - _giz_press[0], ddy = mp.y - _giz_press[1];
    if (ddx * ddx + ddy * ddy > 16.0f) _giz_dragged = true;
    const float dx = io.MouseDelta.x, dy = io.MouseDelta.y;
    if (_giz_dragged && (dx != 0.0f || dy != 0.0f)) {
        if (_giz_button == 1) {
            // Down is closer, the way a scroll toward you is; at speed 1 a
            // pixel is 1% of the distance. Orthographic zooms in every mode.
            if (_ortho) {
                const float k = std::exp(-dy * 0.01f * _cam.speed());
                for (int i = 0; i < 3; i++)
                    _cam.pos[i] = _cam.target[i] + (_cam.pos[i] - _cam.target[i]) * k;
            } else {
                _cam.dolly(-dy * 12.5f);
                _travel = true;
            }
        } else if (_giz_button == 2) {
            _cam.pan(dx * 2.0f, dy * 2.0f);
            _travel = true;
        } else if (_giz_button == 0) {
            _cam.turn(dx * 1.5f, dy * 1.5f);
            if (_ortho_auto) set_ortho(false);
            _anim = false;
        }
        _dirty = true;
    }
    return true;
}

void ViewportPanel::draw_gizmo() const {
    const GizmoLayout g = gizmo_layout(_img_x, _img_y, _img_w, _img_h);
    if (!g.shown) return;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const bool light = light_backdrop();
    if (_giz_hover || (_giz_down && _giz_button == 0))
        dl->AddCircleFilled(g.c, g.R + px(4.0f), light ? IM_COL32(0, 0, 0, 22)
                                                       : IM_COL32(255, 255, 255, 38), 48);

    int order[6] = {0, 1, 2, 3, 4, 5};
    float z[6];
    ImVec2 at[6];
    for (int a = 0; a < 6; a++) {
        float v[3];
        gizmo_axis(_cam, a, v);
        z[a] = v[2];
        at[a] = ImVec2(g.c.x + v[0] * g.R * 0.78f, g.c.y + v[1] * g.R * 0.78f);
    }
    std::sort(order, order + 6, [&](int a, int b) { return z[a] < z[b]; });
    const char* names[3] = {"X", "Y", "Z"};
    for (int a : order) {
        const int k = a % 3;
        const bool hot = _giz_hot == a;
        // Dimmed toward the back, so the ball reads as a ball.
        const float shade = 0.55f + 0.45f * (z[a] * 0.5f + 0.5f);
        ImVec4 c = ImGui::ColorConvertU32ToFloat4(kAxisCol[k]);
        c.x *= shade; c.y *= shade; c.z *= shade;
        const ImU32 col = ImGui::ColorConvertFloat4ToU32(c);
        if (a < 3) {
            dl->AddLine(g.c, at[a], col, px(2.0f));
            dl->AddCircleFilled(at[a], px(hot ? 10.0f : 9.0f), col, 24);
            const ImVec2 ts = ImGui::CalcTextSize(names[k]);
            dl->AddText(ImVec2(at[a].x - ts.x * 0.5f, at[a].y - ts.y * 0.5f),
                        hot ? IM_COL32(255, 255, 255, 255) : IM_COL32(0, 0, 0, 230),
                        names[k]);
        } else {
            ImVec4 fill = c;
            fill.w = hot ? 0.85f : 0.35f;
            dl->AddCircleFilled(at[a], px(7.0f), ImGui::ColorConvertFloat4ToU32(fill), 20);
            dl->AddCircle(at[a], px(7.0f), col, 20, px(1.5f));
        }
    }

    // zoom, pan, projection -- drawn, since no icon face is embedded.
    for (int i = 0; i < 3; i++) {
        const bool hot = _giz_hot == 6 + i || (_giz_down && _giz_button == i + 1);
        const ImVec2 c = g.btn[i];
        const ImU32 hot_fill = light ? IM_COL32(20, 22, 26, 225) : IM_COL32(255, 255, 255, 70);
        dl->AddCircleFilled(c, g.rb, hot ? hot_fill : IM_COL32(20, 22, 26, 170), 24);
        const ImU32 ink = IM_COL32(235, 235, 235, 235);
        const float u = g.rb * 0.5f, t = px(1.6f);
        if (i == 0) {
            dl->AddCircle(ImVec2(c.x - u * 0.2f, c.y - u * 0.2f), u * 0.75f, ink, 16, t);
            dl->AddLine(ImVec2(c.x + u * 0.35f, c.y + u * 0.35f),
                        ImVec2(c.x + u, c.y + u), ink, t * 1.3f);
        } else if (i == 1) {
            dl->AddLine(ImVec2(c.x - u, c.y), ImVec2(c.x + u, c.y), ink, t);
            dl->AddLine(ImVec2(c.x, c.y - u), ImVec2(c.x, c.y + u), ink, t);
            const float a = u * 0.35f;
            for (int d = 0; d < 4; d++) {
                const float ex = d == 0 ? -u : d == 1 ? u : 0.0f;
                const float ey = d == 2 ? -u : d == 3 ? u : 0.0f;
                const ImVec2 tip(c.x + ex, c.y + ey);
                const float bx = ex == 0 ? a : (ex < 0 ? a : -a);
                const float by = ey == 0 ? a : (ey < 0 ? a : -a);
                if (ex != 0) {
                    dl->AddLine(tip, ImVec2(tip.x + bx, tip.y - a), ink, t);
                    dl->AddLine(tip, ImVec2(tip.x + bx, tip.y + a), ink, t);
                } else {
                    dl->AddLine(tip, ImVec2(tip.x - a, tip.y + by), ink, t);
                    dl->AddLine(tip, ImVec2(tip.x + a, tip.y + by), ink, t);
                }
            }
        } else if (_ortho) {
            // Parallel edges: a square grid.
            dl->AddRect(ImVec2(c.x - u, c.y - u), ImVec2(c.x + u, c.y + u), ink, 0.0f, 0, t);
            dl->AddLine(ImVec2(c.x, c.y - u), ImVec2(c.x, c.y + u), ink, t);
            dl->AddLine(ImVec2(c.x - u, c.y), ImVec2(c.x + u, c.y), ink, t);
        } else {
            // Converging edges: the same grid seen in perspective.
            const ImVec2 q[4] = {ImVec2(c.x - u * 0.55f, c.y - u * 0.8f),
                                 ImVec2(c.x + u * 0.55f, c.y - u * 0.8f),
                                 ImVec2(c.x + u, c.y + u * 0.8f),
                                 ImVec2(c.x - u, c.y + u * 0.8f)};
            dl->AddPolyline(q, 4, ink, ImDrawFlags_Closed, t);
            dl->AddLine(ImVec2(c.x, q[0].y), ImVec2(c.x, q[2].y), ink, t);
            dl->AddLine(ImVec2(c.x - u * 0.78f, c.y), ImVec2(c.x + u * 0.78f, c.y), ink, t);
        }
    }

    // Not an ImGui item, so the usual hover delay is kept by hand: a tooltip
    // that opens the instant the pointer crosses the ball covers it.
    const int on = _giz_down ? -2 : _giz_hot >= 6 ? _giz_hot : _giz_hover ? -1 : -2;
    if (on != _giz_tip_on) {
        _giz_tip_on = on;
        _giz_tip_since = ImGui::GetTime();
    }
    if (on != -2 && ImGui::GetTime() - _giz_tip_since > 0.6) {
        if (_giz_hot == 6) ui::SetTooltip(msg::gizmo_zoom_help);
        else if (_giz_hot == 7) ui::SetTooltip(msg::gizmo_pan_help);
        else if (_giz_hot == 8)
            ui::SetTooltip(_ortho ? msg::gizmo_to_perspective
                                               : msg::gizmo_to_ortho);
        else if (_giz_hover) ui::SetTooltip(msg::gizmo_help);
    }
}

void ViewportPanel::draw_overlays() {
    if (!same_pose(_cam, _focus_pose)) _focus_until = ImGui::GetTime() + 0.45;
    _focus_pose = _cam;
    float w2c[12], eye[3], fx, fy;
    int model;
    nav_camera((int)_img_w, (int)_img_h, w2c, fx, fy, model, eye);
    auto project = [&](const float p[3], ImVec2& pixel) {
        float ray[3], u, v;
        for (int r = 0; r < 3; r++)
            ray[r] = w2c[r*4]*p[0] + w2c[r*4+1]*p[1] + w2c[r*4+2]*p[2] + w2c[r*4+3];
        if (!viewer_ray_pixel(model, ray, u, v)) return false;
        pixel = ImVec2(_img_x + _img_w/2 + fx*u, _img_y + _img_h/2 + fy*v);
        return std::isfinite(pixel.x) && std::isfinite(pixel.y);
    };
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const bool light = light_backdrop();
    dl->PushClipRect(ImVec2(_img_x, _img_y), ImVec2(_img_x+_img_w, _img_y+_img_h), true);
    if ((_cam.mode == NavCamera::Turntable || _cam.mode == NavCamera::Trackball)
        && ImGui::GetTime() < _focus_until) {
        ImVec2 p;
        if (project(_cam.target, p)) {
            dl->AddCircle(p, 6, IM_COL32(0, 0, 0, 220), 20, 4);
            dl->AddCircle(p, 6, IM_COL32(255, 210, 80, 255), 20, 2);
            dl->AddCircleFilled(p, 1.5f, IM_COL32(255, 210, 80, 255));
        }
    }
    if (_views && _show_cams) {
        const auto S = spirula::Sim3::from_3x4(_m2s) * _views_m2s.inverse();
        const float size = 0.08f * _home_dist * _frustum_scale;
        for (const auto& b : _views->slot) {
            if (!b.set) continue;
            NavCamera saved;
            for (int k = 0; k < 3; k++) saved.pos[k] = (float)b.pos[k];
            for (int k = 0; k < 4; k++) saved.rot[k] = (float)b.rot[(k+1)%4];
            float pose[12]; saved.c2w(pose);
            const int w = 1000, h = (int)(w / (b.aspect > 0 ? b.aspect : 1.0f));
            float sx, sy;
            const int saved_model = b.ortho ? 4 : std::clamp(b.cam_model, 0, 4);
            fov_to_intrinsics(b.fov_deg, w, kViewerCameraModels[saved_model].name, sx, sy);
            if (saved_model == 3) { sx = w/(2*3.14159265f); sy = h/3.14159265f; }
            const float dist[8] = {};
            auto shape = camhost::frustum_template(saved_model, 0, w, h, sx, sy, w/2.f, h/2.f, dist);
            auto mapped = [&](camhost::FrustumPoint p) {
                double local[3], world[3];
                for (int r = 0; r < 3; r++)
                    local[r] = pose[r*4+3] + size/S.s * (pose[r*4]*p.x - pose[r*4+1]*p.y - pose[r*4+2]*p.z);
                S.apply(local, world);
                return std::array<float, 3>{(float)world[0], (float)world[1], (float)world[2]};
            };
            auto line = [&](camhost::FrustumPoint a, camhost::FrustumPoint b) {
                ImVec2 pa, pb;
                if (project(mapped(a).data(), pa) && project(mapped(b).data(), pb)
                    && std::abs(pa.x-pb.x) < _img_w/2 && std::abs(pa.y-pb.y) < _img_h/2)
                    dl->AddLine(pa, pb, light ? IM_COL32(118, 70, 214, 230)
                                              : IM_COL32(180, 125, 255, 230), 1.5f);
            };
            for (const auto& l : shape.lines) {
                for (size_t i = 1; i < l.pts.size(); i++) line(l.pts[i-1], l.pts[i]);
                if (l.closed && !l.pts.empty()) line(l.pts.back(), l.pts.front());
            }
            for (const auto& p : shape.anchors) line({0,0,0}, p);
        }
    }
    dl->PopClipRect();
    if (_interactor) {
        ViewportOverlay ov;
        ov.dl = ImGui::GetWindowDrawList();
        ov.x = _img_x;
        ov.y = _img_y;
        ov.w = _img_w;
        ov.h = _img_h;
        ov.grid = _show_grid && external_grid();
        ov.grid_cell = world_grid_cell();
        ov.light = light;
        ov.dl->PushClipRect(ImVec2(_img_x, _img_y),
                            ImVec2(_img_x + _img_w, _img_y + _img_h), true);
        _interactor->draw_viewport_overlay(ov);
        ov.dl->PopClipRect();
    }
    draw_gizmo();
}

// ---------------------------------------------------------------------------
// Draw
// ---------------------------------------------------------------------------

namespace {

// Unscaled widths: the buffer combo on the row, the fields of the options
// panel, which is wide enough for two of them side by side, and the corner the
// gizmo keeps at the image's top right.
constexpr float kBufferW = 130.0f, kOptionW = 170.0f, kOptionsW = 360.0f, kGizmoW = 90.0f;

// The row and the panel float over the picture, so their widgets are made
// opaque enough to read over a bright render.
void push_overlay_colors() {
    const ImGuiStyle& st = ImGui::GetStyle();
    auto solid = [&](ImGuiCol c) {
        ImVec4 v = st.Colors[c];
        v.w = std::max(v.w, 0.85f);
        ImGui::PushStyleColor(c, v);
    };
    for (ImGuiCol c : {ImGuiCol_Button, ImGuiCol_FrameBg, ImGuiCol_FrameBgHovered})
        solid(c);
}
constexpr int kOverlayColors = 3;

// A child's background, drawn in its own draw list: imgui puts a child's
// decorations in its parent's, under the image submitted after it.
void overlay_backdrop(ImU32 fill, bool border, float r = -1.0f) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    const ImVec2 p = ImGui::GetWindowPos();
    const ImVec2 q(p.x + ImGui::GetWindowWidth(), p.y + ImGui::GetWindowHeight());
    if (r < 0.0f) r = ImGui::GetStyle().ChildRounding;
    dl->AddRectFilled(p, q, fill, r);
    if (border) dl->AddRect(p, q, ImGui::GetColorU32(ImGuiCol_Border), r);
}

}  // namespace

// One short row over the image's top-left corner, so the picture keeps the
// pane's whole height. Child windows drawn before the image still render above
// it and take the pointer from it; the row wraps in a narrow pane.
void ViewportPanel::draw_controls(bool engine, const ImVec2& avail) {
    const ImGuiStyle& st = ImGui::GetStyle();
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const float margin = px(6.0f);
    const float row_w = std::max(px(120.0f), avail.x - 2.0f * margin - px(kGizmoW));
    const float panel_w = std::min(px(kOptionsW), avail.x - 2.0f * margin);
    // The options panel closes like a menu: on a click anywhere else.
    const bool clicked = ImGui::IsMouseClicked(ImGuiMouseButton_Left) ||
                         ImGui::IsMouseClicked(ImGuiMouseButton_Right) ||
                         ImGui::IsMouseClicked(ImGuiMouseButton_Middle);
    if (_options_open && clicked && !_options_hovered && !_options_button_hovered &&
        !ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopupId | ImGuiPopupFlags_AnyPopupLevel))
        _options_open = false;

    auto text_w = [](const char* s) { return ImGui::CalcTextSize(s).x; };
    // How much of the current row is used. TRACKED rather than read back from
    // ImGui's last-item rectangle, which picks up a hovered tooltip's contents.
    float used = 0.0f;
    auto place = [&](float w) {
        if (used > 0.0f && used + st.ItemSpacing.x + w <= row_w) {
            ImGui::SameLine();
            used += st.ItemSpacing.x + w;
        } else {
            used = w;
        }
    };
    auto note = [&](const std::string& s) {
        place(text_w(s.c_str()));
        ImGui::AlignTextToFramePadding();
        ui::TextDisabledRaw(s);
    };

    push_overlay_colors();
    ImGui::SetCursorScreenPos(ImVec2(origin.x + margin, origin.y + margin));
    const ImGuiWindowFlags overlay = ImGuiWindowFlags_NoScrollbar |
        ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoBackground;
    // A strip of frosted glass: the controls float over the picture rather
    // than sitting in boxes of their own.
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2(px(kSpaceXs), px(kSpaceXs)));
    ImGui::BeginChild("##vpcontrols", ImVec2(0.0f, 0.0f),
                      ImGuiChildFlags_AutoResizeX | ImGuiChildFlags_AutoResizeY |
                          ImGuiChildFlags_AlwaysUseWindowPadding,
                      overlay);
    ImGui::PopStyleVar();
    overlay_backdrop(ImGui::GetColorU32(fade(kFrameBg, 0.7f)), false, corner_px(10.0f));
    ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0, 0, 0, 0));
    ImGui::PushStyleColor(ImGuiCol_ButtonHovered, fade(kText, 0.10f));
    ImGui::PushStyleColor(ImGuiCol_ButtonActive, fade(kText, 0.16f));
    place(text_w(msg::viewport_options.get()) + 2.0f * st.FramePadding.x);
    const bool was_open = _options_open;
    if (was_open) ImGui::PushStyleColor(ImGuiCol_Button, fade(kText, 0.16f));
    if (ui::Button(msg::viewport_options)) _options_open = !_options_open;
    if (was_open) ImGui::PopStyleColor();
    _options_button_hovered = ImGui::IsItemHovered();
    if (!was_open) ui::help_on_hover(msg::viewport_options_help);

    if (engine && !_buffer_keys.empty()) {
        place(px(kBufferW));
        ImGui::SetNextItemWidth(px(kBufferW));
        // Buffer names ("color", "depth") come from the engine.
        if (ui::BeginComboRaw("##buffer", _buffer_keys[_buffer_idx].c_str())) {
            for (int i = 0; i < (int)_buffer_keys.size(); i++)
                if (ui::SelectableRaw(_buffer_keys[i], i == _buffer_idx)) {
                    _buffer_idx = i;
                    _dirty = true;
                }
            ImGui::EndCombo();
        }
        ui::help_on_hover(msg::viewport_buffer_help);
    }
    place(text_w(msg::viewport_reset_view.get()) + 2.0f * st.FramePadding.x);
    if (ui::Button(msg::viewport_reset_view)) reset_view();
    // Why the image is points and not a render; over a mesh it would be wrong.
    if (!engine && !_preview.has_mesh() && !_preview_limit) {
        note(msg::viewport_dataset_preview.get());
        ui::help_on_hover(msg::viewport_dataset_preview_help);
    }
    if (!engine && _show_counts)
        note(_preview.has_mesh()
                 ? spirula::i18n::format(msg::overlay_triangles, {(long long)_preview.num_triangles()})
                 : spirula::i18n::format(msg::overlay_points, {(long long)_preview.num_points()}));
    const std::string legend = grid_legend();
    if (!legend.empty()) note(legend);
    ImGui::PopStyleColor(3);
    ImGui::EndChild();

    if (_options_open) {
        // As tall as its sections; in a short pane the folded ones make room.
        const float top = ImGui::GetItemRectMax().y + px(4.0f);
        ImGui::SetCursorScreenPos(ImVec2(origin.x + margin, top));
        ImGui::BeginChild("##vpoptions", ImVec2(panel_w, 0.0f),
                          ImGuiChildFlags_AlwaysUseWindowPadding | ImGuiChildFlags_AutoResizeY,
                          ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoBackground);
        overlay_backdrop(ImGui::GetColorU32(ImGuiCol_PopupBg), true);
        draw_options(engine);
        _options_hovered = ImGui::IsWindowHovered(ImGuiHoveredFlags_ChildWindows |
                                                  ImGuiHoveredFlags_AllowWhenBlockedByPopup);
        ImGui::EndChild();
    } else {
        _options_hovered = false;
    }
    ImGui::PopStyleColor(kOverlayColors);
    // The image is laid out where the overlay was not: from the top.
    ImGui::SetCursorScreenPos(origin);
}

void ViewportPanel::set_nav_mode(int mode) {
    const int m = std::clamp(mode, 0, 3);
    if ((int)_cam.mode == m) return;
    _cam.mode = (NavCamera::Mode)m;
    std::fill(_wheel_left, _wheel_left + 6, 0.0f);
    _auto_nav_mode = false;
    _nav_edits++;
}

void ViewportPanel::draw_options(bool engine) {
    const float w = px(kOptionW);
    auto field = [&] { ImGui::SetNextItemWidth(w); };

    // ---- navigation: how the mouse and keys move the view, and about what ----
    // The four modes behave exactly as the web viewer's do; the tooltip names
    // them by substitution so it uses the words the combo just showed.
    if (ui::TreeNodeEx(msg::viewport_sec_navigation, ImGuiTreeNodeFlags_DefaultOpen)) {
        static const spirula::i18n::Msg* kNavModes[] = {
            &msg::nav_turntable, &msg::nav_trackball,
            &msg::nav_first_person, &msg::nav_free_fly};
        int nav = (int)_cam.mode;
        field();
        if (ui::ComboRaw("##navmode", &nav,
                         {kNavModes[0], kNavModes[1], kNavModes[2], kNavModes[3]})) {
            _cam.mode = (NavCamera::Mode)nav;
            _auto_nav_mode = false;
            _nav_edits++;
        }
        ui::help_on_hover(msg::viewport_nav_help,
                          {kNavModes[0]->get(), kNavModes[1]->get(),
                           kNavModes[2]->get(), kNavModes[3]->get()});
        ImGui::SameLine();
        ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
        if (ui::SliderFloatRaw("##speed", &_cam.speed_exp, NavCamera::kSpeedExpMin,
                               NavCamera::kSpeedExpMax, "spd 10^%.1f"))
            _nav_edits++;
        ui::help_on_hover(msg::viewport_speed_help);
        if (has_volume() && _mode != Mode::Preview) {
            if (ui::Checkbox(msg::viewport_stay_inside, &_stay_inside)) keep_in_volume();
            ui::help_on_hover(msg::viewport_stay_inside_help);
        }
        if (_centers_known || has_volume()) {
            namespace fld = spirula::i18n::msg::field;
            auto center_label = [](int mode) -> const char* {
                if (mode == kVolumeCenter) return msg::viewport_center_volume.get();
                const spirula::i18n::Msg* m =
                    fld::choice_label("scene_center", dsparse::kCenterModeNames[mode]);
                return m ? m->get() : dsparse::kCenterModeNames[mode];
            };
            auto is_camera_mode = [](int mode) {
                using M = dsparse::CenterMode;
                return mode == (int)M::CameraMedian || mode == (int)M::CameraMean ||
                       mode == (int)M::CameraFocus;
            };
            field();
            if (ui::BeginComboRaw(ui::detail::label(msg::viewport_center),
                                  center_label(effective_center_mode()))) {
                for (int i = 0; i <= kVolumeCenter; i++) {
                    if (i == kVolumeCenter ? !has_volume()
                                           : !_centers_known || (!_center_has_cameras && is_camera_mode(i)))
                        continue;
                    if (ui::SelectableRaw(center_label(i), i == _center_mode) &&
                        i != _center_mode) {
                        _center_mode = i;
                        _auto_center = false;
                        // What is live now, not what the file held.
                        if (_center_provider) {
                            dsparse::CenterTable live;
                            if (_center_provider(live)) _centers = live;
                        }
                        // The model stays where it is; the pivot moves to the
                        // new centre, and so does the pose Reset view returns to.
                        pivot_on_center();
                    }
                }
                ImGui::EndCombo();
            }
            ui::help_on_hover(msg::viewport_center_help);
        }
        // Only where there is a guess to switch off. Turntable and first-person
        // orbit about the navigated frame's +Z, so this is what they turn about.
        if (!_align_identity) {
            if (ui::Checkbox(msg::viewport_level_cameras, &_level_cameras)) {
                rebuild_m2s();
                _dirty = true;
            }
            ui::help_on_hover(msg::viewport_level_cameras_help);
        }
        if (_views) draw_view_buttons();
        ImGui::TreePop();
    }

    // ---- lens ----
    if (ui::TreeNodeEx(msg::viewport_sec_lens, ImGuiTreeNodeFlags_DefaultOpen)) {
        field();
        if (ui::BeginComboRaw("##cammodel", kViewerCameraModels[_cam_model].label->get())) {
            for (int i : {4, 0, 1, 2, 3})
                if (ui::Selectable(*kViewerCameraModels[i].label, i == _cam_model))
                    set_view_lens(i, _fov_deg[i]);
            ImGui::EndCombo();
        }
        ui::help_on_hover(msg::viewport_projection_help);
        ImGui::SameLine();
        if (fov_max() > 0) {
            ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
            if (ui::SliderFloatRaw("##fov", &_fov_deg[_cam_model],
                                   fov_min(), fov_max(), "fov %.0f\xc2\xb0"))
                _dirty = true;
        } else {
            // Equirectangular has no field of view to set: the image IS the
            // whole sphere.
            ImGui::AlignTextToFramePadding();
            ui::TextDisabledRaw("360\xc2\xb0 x 180\xc2\xb0");
        }
        ui::help_on_hover(msg::viewport_fov_help);
        ImGui::TreePop();
    }

    // ---- what is drawn over the model ----
    // No dataset behind a splat file, so nothing to draw a frustum for.
    const bool cams = (_has_cameras || _views) && _mode != Mode::Hardware;
    const bool points = !engine && !_preview.has_mesh() && _preview.num_points() > 0;
    const bool roi = _mode == Mode::Engine ? _roi_engine != nullptr
                                           : (_roi_preview || _roi_points_inside);
    const bool mesh = !engine && _preview.has_mesh();
    if ((cams || points || roi || mesh || _mode != Mode::Hardware) &&
        ui::TreeNodeEx(msg::viewport_sec_overlays, ImGuiTreeNodeFlags_DefaultOpen)) {
        if (cams) {
            if (ui::Checkbox(msg::viewport_cameras, &_show_cams)) _dirty = true;
            ui::help_on_hover(msg::viewport_cameras_help);
            ImGui::SameLine();
            field();
            ImGui::BeginDisabled(!_show_cams);
            if (ui::SliderFloatRaw("##fsize", &_frustum_scale, 0.1f, 10.0f,
                                   "size x%.2f", ImGuiSliderFlags_Logarithmic))
                _dirty = true;
            ImGui::EndDisabled();
            ui::help_on_hover(msg::viewport_frustum_size_help);
        }
        if (points) {
            field();
            const std::string fmt = spirula::i18n::format(msg::viewport_point_size, {"%.1f"});
            if (ui::SliderFloatRaw("##psize", &_point_px, 1.0f, 5.0f, fmt.c_str(),
                                   ImGuiSliderFlags_AlwaysClamp))
                _dirty = true;
            ui::help_on_hover(msg::viewport_point_size_help);
        }
        if (_mode != Mode::Hardware) {
            if (ui::Checkbox(msg::viewport_grid, &_show_grid)) _dirty = true;
            ui::help_on_hover(msg::viewport_grid_help);
        }
        if (roi) {
            if (_mode != Mode::Hardware) ImGui::SameLine();
            if (ui::Checkbox(msg::viewport_region, &_show_roi)) _dirty = true;
            ui::help_on_hover(msg::viewport_region_help);
        }
        if (mesh) {
            if (ui::Checkbox(msg::viewport_shading, &_mesh_shade)) _dirty = true;
            if (_mesh_shade) {
                ImGui::SameLine();
                if (ui::Checkbox(msg::viewport_flat_shading, &_mesh_flat)) _dirty = true;
                ui::help_on_hover(msg::viewport_flat_shading_help);
            }
            // Nothing to switch off when the mesh has no color of its own.
            if (_preview.mesh_color_kind() != 0) {
                ImGui::SameLine();
                if (ui::Checkbox(msg::viewport_mesh_color, &_mesh_color_on)) _dirty = true;
                ui::help_on_hover(msg::viewport_mesh_color_help);
            }
        }
        ImGui::TreePop();
    }

    // ---- what shows behind the model ----
    if (background_options() &&
        ui::TreeNodeEx(msg::viewport_sec_background, ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::SetNextItemWidth(px(120.0f));
        const int was = _bg_mode;
        if (ui::ComboWithHelpRaw("##bgmode", &_bg_mode, msg::viewport_bg_help,
                                 {{msg::viewport_bg_sky, msg::viewport_bg_sky_help},
                                  {msg::viewport_bg_solid, msg::viewport_bg_solid_help},
                                  {msg::viewport_bg_image, msg::viewport_bg_image_help}})) {
            // The picture is held only while it shows; back on, it is read again.
            if (was == 2) _bg_picture = nullptr;
            if (_bg_mode == 2) load_background_picture();
            _dirty = true;
        }
        if (_bg_mode == 1) {
            ImGui::SameLine();
            if (ui::ColorEdit3Raw("##bgcol", _bg_color, ImGuiColorEditFlags_NoInputs))
                _dirty = true;
        } else if (_bg_mode == 2) {
            ImGui::SameLine();
            if (ui::IconButtonRaw("##bgimage_pick", Icon::Folder)) {
                std::string dir;
                if (!_bg_image.empty()) {
                    std::error_code ec;
                    dir = std::filesystem::u8path(_bg_image).parent_path().u8string();
                    if (!std::filesystem::is_directory(std::filesystem::u8path(dir), ec))
                        dir.clear();
                }
                _bg_dialog.open(msg::viewport_bg_image.get(), FileDialog::Mode::File,
                                {".png", ".jpg", ".jpeg", ".webp", ".hdr", ".exr"}, dir);
            }
            ui::help_on_hover(msg::viewport_bg_image_help);
            // The name alone, red when it did not load; the path or why on hover.
            std::string name = "-";
            if (!_bg_image.empty())
                name = std::filesystem::u8path(_bg_image).filename().u8string();
            const std::string shown = ui::detail::elide_end(name.c_str(), px(150.0f));
            ImGui::SameLine();
            if (!_bg_error.empty()) ui::TextColoredRaw(kErr, shown);
            else ui::TextRaw(shown);
            if (!_bg_image.empty() && ImGui::IsItemHovered())
                ui::SetTooltipRaw(_bg_error.empty() ? _bg_image : _bg_error);
            if (_bg_picture) {
                int axes = _bg_axes >= 0 ? _bg_axes : _bg_named_axes;
                const std::initializer_list<ui::ComboChoice> choices = {
                    {msg::panorama_axes_y_to_z, msg::panorama_axes_y_to_z_help},
                    {msg::panorama_axes_z_to_y, msg::panorama_axes_z_to_y_help},
                    {msg::panorama_axes_unchanged, msg::panorama_axes_unchanged_help}};
                ImGui::SetNextItemWidth(
                    ui::combo_fit_width(choices, 0.5f * ImGui::GetContentRegionAvail().x));
                if (ui::ComboWithHelpRaw("##bgaxes", &axes, msg::panorama_axes_help, choices)) {
                    _bg_axes = axes;
                    _dirty = true;
                }
                ImGui::SameLine();
                ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x);
                const std::string fmt =
                    spirula::i18n::format(msg::panorama_azimuth, {"%.0f\xc2\xb0"});
                if (ui::SliderFloatRaw("##bgheading", &_bg_heading, 0.0f, 360.0f, fmt.c_str()))
                    _dirty = true;
                ui::help_on_hover(msg::viewport_bg_heading_help);
            }
        }
        ImGui::TreePop();
    }

    // ---- how the model is rendered ----
    if (!engine || (_mode == Mode::Hardware && !_scene_options)) return;
    if (!ui::TreeNodeEx(msg::viewport_sec_rendering, ImGuiTreeNodeFlags_DefaultOpen)) return;
    if (_mode != Mode::Hardware) {
        field();
        // Only the first entry is a word; the rest are numbers, and a
        // percentage is a percentage in every language.
        const char* scales[] = {msg::viewport_scale_auto.get(), "50%", "75%", "100%"};
        if (ui::ComboRaw(ui::detail::label(msg::viewport_scale), &_scale_idx, scales, 4))
            _dirty = true;
        ui::help_on_hover(msg::viewport_scale_help);
        // "Live" is about keeping up with training; a file does not move.
        if (_has_cameras) {
            ImGui::SameLine();
            ui::Checkbox(msg::viewport_live, &_auto_refresh);
            ui::help_on_hover(msg::viewport_live_help);
        }
    }
    // A training session renders what it is training; only a file being
    // LOOKED at can be drawn a different way than it was made.
    if (_scene_options) draw_scene_options();
    ImGui::TreePop();
}

void ViewportPanel::draw_scene_options() {
    auto field = [] { ImGui::SetNextItemWidth(px(kOptionW)); };
    field();
    // Primitive names are identifiers (they are what --primitive takes).
    if (ui::ComboRaw(ui::detail::label(msg::opt_primitive), &_primitive_idx, kViewerPrimitives,
                     kNumViewerPrimitives)) {
        if (_on_primitive_changed) _on_primitive_changed();
        if (_mode == Mode::Engine || _mode == Mode::Hardware) refresh_buffer_keys();
        _dirty = true;
    }
    ui::help_on_hover(msg::viewport_primitive_help);
    if (_sh_degree_max > 0) {
        field();
        // Capped at what the file actually carries -- bands it has not got
        // cannot be drawn. Degrees are numbers in every language.
        if (ui::SliderInt(msg::viewport_sh_degree, &_sh_degree, 0, _sh_degree_max)) _dirty = true;
        ui::help_on_hover(msg::viewport_sh_degree_help);
    }
    if (_sb_lobes_max > 0) {
        field();
        if (ui::SliderInt(msg::viewport_sb_lobes, &_sb_lobes, 0, _sb_lobes_max)) _dirty = true;
        ui::help_on_hover(msg::viewport_sb_lobes_help);
    }
    const char* gamuts[kNumViewerGamuts];
    gamuts[0] = msg::viewport_gamut_none.get();
    for (int i = 1; i < kNumViewerGamuts; i++) {
        const char* gamut = kViewerGamuts[i];
        gamuts[i] = std::strcmp(gamut, "ProPhotoRGB") == 0
            ? spirula::i18n::msg::dataset::gamut_prophotorgb.get() : gamut;
    }
    auto apply = [&] {
        if (_apply_color_space)
            _apply_color_space(kViewerGamuts[_gamut_idx], _transfer_idx, _linear_color);
        _dirty = true;
    };
    field();
    if (ui::ComboRaw(ui::detail::label(msg::viewport_gamut), &_gamut_idx, gamuts,
                     kNumViewerGamuts))
        apply();
    ui::help_on_hover(msg::viewport_gamut_help);
    if (ui::Checkbox(msg::viewport_linear_color, &_linear_color)) apply();
    ui::help_on_hover(msg::viewport_linear_help);
    field();
    // Transfer names are the identifiers --splat-color-transfer takes.
    if (ui::ComboRaw(ui::detail::label(msg::viewport_transfer), &_transfer_idx,
                     colorspace::kTransfers, kNumViewerTransfers))
        apply();
    ui::help_on_hover(msg::viewport_transfer_help);
}

void ViewportPanel::draw(bool training, int step) {
    const double now = ImGui::GetTime();
    note_motion(now);
    // Every frame, not in the options: a pick outlives the overlay closing.
    if (_bg_dialog.draw()) {
        _bg_image = _bg_dialog.result();
        _bg_axes = -1;
        load_background_picture();
        _dirty = true;
    }
    // Seconds per training step, from the steps the caller reports. Measured
    // here rather than taken from the trainer's own timing because what the
    // refresh has to be paced against is how fast the number it displays is
    // moving, which is the same thing the user sees.
    if (step >= 0 && step != _last_seen_step) {
        if (_last_seen_step >= 0 && step > _last_seen_step && _last_step_time > 0) {
            double per = (now - _last_step_time) / (step - _last_seen_step);
            _step_secs = _step_secs > 0 ? 0.8 * _step_secs + 0.2 * per : per;
        }
        _last_seen_step = step;
        _last_step_time = now;
    }

    ImVec2 avail = ImGui::GetContentRegionAvail();
    if (_image_w > 0.0f) avail.x = std::min(avail.x, _image_w);
    avail.x = std::max(avail.x, 64.0f);
    avail.y = std::max(avail.y, 64.0f);
    _last_avail_w = avail.x;
    _last_avail_h = avail.y;

    if (_mode == Mode::None) {
        ImGui::Dummy(ImVec2(avail.x, avail.y * 0.4f));
        const char* line = _last_error.empty()
            ? msg::viewport_open_a_dataset.get() : _last_error.c_str();
        float tw = ImGui::CalcTextSize(line).x;
        ImGui::SetCursorPosX(std::max(0.0f, (ImGui::GetWindowWidth() - tw) * 0.5f));
        ui::TextDisabledRaw(line);
        return;
    }
    draw_controls(_mode == Mode::Engine || _mode == Mode::Hardware, avail);

    if (_mode == Mode::Hardware) {
        try {
            const int W = preview_display_size(avail.x);
            const int H = preview_display_size(avail.y);
            const float scale = preview_scale(W, H);
            const unsigned tex = pump_hardware(std::max(1, int(W * scale)), std::max(1, int(H * scale)));
            ImGui::Image((ImTextureID)(intptr_t)tex, ImVec2(float(W), float(H)), ImVec2(0,1), ImVec2(1,0));
            if (_wipe_splits) draw_wipe(ImGui::GetItemRectMin(), ImGui::GetItemRectSize());
            handle_input(float(H));
        } catch (const std::exception& e) {
            _last_error = e.what(); _hardware.destroy(); _mode = Mode::None;
            ui::TextDisabledRaw(_last_error);
        }
        return;
    }
    if (_mode == Mode::Preview) draw_preview(avail);
    else                        draw_engine(training, avail, step);
}

bool ViewportPanel::light_backdrop() const {
    return light_theme() && (_mode == Mode::Preview || _mode == Mode::Hardware);
}

unsigned ViewportPanel::pump_hardware(int W, int H) {
    if (!_hardware.loaded()) _hardware.load(_hardware_path, _hardware_center, _hardware_unit);
    float view[16], fx, fy;
    view_matrix(view); compute_intrinsics(W, H, fx, fy);
    if (_ortho) { fx *= _m2s_scale; fy *= _m2s_scale; }
    auto gamut = spirula::gamut_to_rec709(kViewerGamuts[_gamut_idx]);
    HardwareSplatRenderer::Buffer buffer = HardwareSplatRenderer::Buffer::Rgb;
    if (!_buffer_keys.empty()) HardwareSplatRenderer::buffer(_buffer_keys[_buffer_idx], buffer);
    _hardware.set_light(light_backdrop());
    _hardware_tex = _hardware.render(W, H, view, _cam_model, fx, fy,
        _primitive_idx, _sh_degree, gamut.data(), _transfer_idx, _linear_color, buffer,
        _sb_lobes);
    _refining = _hardware.refining();
    return _hardware_tex;
}

void ViewportPanel::limit_preview_pixels(int pixels) {
    if (!_preview_max_side) {
        int texture = 0, renderbuffer = 0;
        glGetIntegerv(GL_MAX_TEXTURE_SIZE, &texture);
        glGetIntegerv(0x84e8 /* GL_MAX_RENDERBUFFER_SIZE */, &renderbuffer);
        _preview_max_side = std::max(1, std::min(texture, renderbuffer));
    }
    if (_preview_limit != pixels) _dirty = true;
    _preview_limit = pixels;
}

int ViewportPanel::preview_display_size(float extent) const {
    return int(_preview_limit ? std::max(extent, 64.f) : std::clamp(extent, 64.f, 4096.f));
}

float ViewportPanel::preview_scale(int w, int h) const {
    if (!_preview_limit) return 1;
    return std::min({1.f, float(_preview_max_side) / std::max(w, h),
                     std::sqrt(float(_preview_limit) / (float(w) * h))});
}

unsigned ViewportPanel::pump_preview(const ImVec2& avail, int& W, int& H) {
    W = preview_display_size(avail.x);
    H = preview_display_size(avail.y);
    // A still view keeps its frame: redrawing ~10M points at the GUI frame rate
    // kept the GPU busy whenever the pointer moved. A tool taking over the grid
    // does not set _dirty, so the flag is compared.
    const bool grid = _show_grid && !external_grid();
    const bool light = light_backdrop();
    if (_preview_tex && !_dirty && !_moved_last_draw && grid == _preview_grid &&
        light == _preview_light && W == _preview_display_w && H == _preview_display_h)
        return _preview_tex;
    _preview_display_w = W;
    _preview_display_h = H;
    _preview_grid = grid;
    _preview_light = light;
    _dirty = false;
    const float scale = preview_scale(W, H);
    float view[16];
    view_matrix(view);
    float fx, fy;
    compute_intrinsics(W, H, fx, fy);
    if (_ortho) { fx *= _m2s_scale; fy *= _m2s_scale; }
    float target[3];
    model_point(_cam.target, target);
    // Every switch the Options panel sets is read here, at the render that
    // clears _dirty: one handed over earlier would be a click behind.
    _preview.set_mesh_display(_mesh_shade, _mesh_flat, _mesh_color_on);
    _preview.set_light(light);
    _preview.set_overlay(_roi_preview, _show_roi);
    _preview.dim_points_outside(_roi_points_inside, _show_roi);
    PreviewStyle style;
    style.point_px = std::max(_point_px * scale, 1.0f);
    style.bold_from = _bold_from;
    style.bold = _bold;
    _preview_tex = _preview.render(std::max(1, int(W * scale)), std::max(1, int(H * scale)), view,
                                   (PreviewProjection)_cam_model,
                                   fx / (0.5f * W), fy / (0.5f * H),
                                   _home_dist, nav_dist() / _m2s_scale, target,
                                   _show_cams, _frustum_scale, grid, &style);
    return _preview_tex;
}

void ViewportPanel::draw_preview(const ImVec2& avail) {
    int W, H;
    const unsigned tex = pump_preview(avail, W, H);
    float fx, fy;
    compute_intrinsics(W, H, fx, fy);
    if (_ortho) { fx *= _m2s_scale; fy *= _m2s_scale; }
    if (!tex) {
        ui::TextDisabled(msg::viewport_render_failed);
        return;
    }
    // FBO textures are bottom-up; flip V.
    ImGui::Image((ImTextureID)(intptr_t)tex, ImVec2((float)W, (float)H),
                 ImVec2(0, 1), ImVec2(1, 0));
    handle_input((float)H);
    if (_wipe_splits)
        draw_wipe(ImGui::GetItemRectMin(), ImGui::GetItemRectSize());

    // A tool's pick is what is seen there, handed over instead of recentred on.
    if (_tool_pick) {
        _tool_pick = false;
        _tool_pick_done = true;
        _tool_pick_hit = false;
        const float u = (_tool_pick_uv[0] - 0.5f) * (float)W / fx;
        const float v = (_tool_pick_uv[1] - 0.5f) * (float)H / fy;
        float dcv[3], m[12];
        model_c2w(m);
        if (viewer_pixel_ray(_cam_model, u, v, dcv)) {
            float ro[3] = {m[3], m[7], m[11]}, rd[3], p[3];
            for (int r = 0; r < 3; r++)
                rd[r] = m[r*4+0]*dcv[0] - m[r*4+1]*dcv[1] - m[r*4+2]*dcv[2];
            if (_ortho)
                for (int r = 0; r < 3; r++) ro[r] += m[r*4]*u - m[r*4+1]*v;
            const double at = render::surface_depth(_preview.look_along(ro, rd), !_preview.has_mesh());
            if (at > 0.0) {
                for (int r = 0; r < 3; r++) p[r] = ro[r] + (float)at * rd[r];
                shared_point(p, _tool_pick_at);
                _tool_pick_hit = true;
            }
        }
    }

    // Double-click centering: CPU pick against the displayed point cloud
    // (nearest point along the cursor ray, 3% angular cone).
    if (_dbl_pending) {
        _dbl_pending = false;
        float u = (_dbl_u - 0.5f) * (float)W / fx;
        float v = (_dbl_v - 0.5f) * (float)H / fy;
        float dcv[3];
        if (viewer_pixel_ray(_cam_model, u, v, dcv)) {
            float m[12];
            model_c2w(m);
            float ro[3] = {m[3], m[7], m[11]}, rd[3], p[3];
            // CV ray -> world through the OpenGL c2w (y/z column flip).
            for (int r = 0; r < 3; r++)
                rd[r] = m[r*4+0]*dcv[0] - m[r*4+1]*dcv[1] - m[r*4+2]*dcv[2];
            float hit[3];
            if (_ortho)
                for (int r = 0; r < 3; r++) ro[r] += m[r*4]*u - m[r*4+1]*v;
            if (_preview.pick_point(ro, rd, p)) {
                shared_point(p, hit);
                recenter_at(hit);
            }
        }
    }

    draw_overlays();
}

// Adaptive render scale (`Auto`, the default).
//
// A trained scene at full viewport resolution costs enough per frame that
// dragging the camera feels like dragging a slideshow -- and during training
// it is also time taken from the trainer. Half resolution while the camera
// moves and full resolution once it settles gets both: the frame you are
// steering by is cheap, and the frame you stop to look at is sharp.
//
// Motion is detected by comparing the pose to last frame's rather than by
// hooking the six places that move it (mouse, wheel, keyboard, gamepad, view
// reset, double-click recentre) -- one probe cannot miss one of them. It runs
// in every scale mode, not only `Auto`: the same signal now also decides how
// often a render is submitted, and a camera being dragged at a fixed 100%
// must not look idle.
void ViewportPanel::note_motion(double now) {
    constexpr double kSettle = 0.25;   // seconds of stillness before full res
    float pose[13];
    for (int i = 0; i < 3; i++) pose[i] = _cam.pos[i];
    for (int i = 0; i < 4; i++) pose[3 + i] = _cam.rot[i];
    for (int i = 0; i < 3; i++) pose[7 + i] = _cam.target[i];
    pose[10] = _ortho ? 1.0f : 0.0f;
    pose[11] = (float)_cam_model;
    pose[12] = _fov_deg[_cam_model];
    _moved_last_draw = std::memcmp(pose, _last_pose, sizeof pose) != 0;
    if (_moved_last_draw) {
        std::memcpy(_last_pose, pose, sizeof pose);
        _last_move = now;
    }

    const bool moving = (now - _last_move) < kSettle;
    // Crossing back into stillness has to force one more render, or the
    // preview would sit at half resolution until something else dirtied it.
    if (moving != _moving) {
        _moving = moving;
        _dirty = true;
    }
}

// Side-by-side link: the whole navigation state, so the two panels are one
// view shown two ways. The camera model and its FOV travel with the pose --
// a fisheye splat render next to a pinhole mesh render is not a comparison.
void ViewportPanel::sync_view_from(const ViewportPanel& src) {
    if (&src == this) return;
    if (std::memcmp(&_cam, &src._cam, sizeof(NavCamera)) == 0 &&
        _cam_model == src._cam_model && _ortho == src._ortho &&
        _previous_cam_model == src._previous_cam_model &&
        _fov_deg[_cam_model] == src._fov_deg[src._cam_model])
        return;
    _cam = src._cam;
    _cam_model = src._cam_model;
    _previous_cam_model = src._previous_cam_model;
    _ortho = src._ortho;
    _ortho_auto = src._ortho_auto;
    for (int i = 0; i < 5; i++) _fov_deg[i] = src._fov_deg[i];
    _home = src._home;
    _home_dist = src._home_dist;
    // A glide travels too: the master is picked a frame late, so a pane left
    // behind would otherwise pull the view back.
    _glide = src._glide;
    _glide_t0 = src._glide_t0;
    _glide_from = src._glide_from;
    _glide_to = src._glide_to;
    _glide_last = src._glide_last;
    _dirty = true;
}

float ViewportPanel::render_scale() {
    if (_scale_idx != 0)
        return _scale_idx == 1 ? 0.5f : _scale_idx == 2 ? 0.75f : 1.0f;
    return _moving ? 0.5f : 1.0f;
}

// Render resolution, ASPECT PRESERVED.
//
// Clamping width and height independently is what put black bars down the
// sides of a wide window: a 2560x1350 viewport at 100% became a 1920x1350
// render, which the aspect-fit blit below then drew only 1920 wide -- while
// `Auto`'s half-resolution path, being under the cap, filled the width. The
// image changed size every time the camera stopped moving, which is the
// hiccup. One factor for both axes cannot do that.
void ViewportPanel::render_size(const ImVec2& avail, int& W, int& H) const {
    // A budget rather than a per-axis cap: what has to be bounded is the
    // render's cost -- pixels, and the trainer time they take. 4K's worth is
    // enough that "100%" means 100% on any ordinary display.
    constexpr double kMaxPixels = 3840.0 * 2160.0;
    constexpr double kMaxDim = 4096.0;   // texture-size safety
    const float scale = _scale_idx != 0
        ? (_scale_idx == 1 ? 0.5f : _scale_idx == 2 ? 0.75f : 1.0f)
        : (_moving ? 0.5f : 1.0f);
    double w = std::max(1.0, (double)avail.x * scale);
    double h = std::max(1.0, (double)avail.y * scale);
    double k = 1.0;
    if (w * h > kMaxPixels) k = std::sqrt(kMaxPixels / (w * h));
    if (w * k > kMaxDim) k = kMaxDim / w;
    if (h * k > kMaxDim) k = kMaxDim / h;
    // The floor is per-axis on purpose: a viewport dragged down to a sliver is
    // not worth preserving the aspect of, and the engine wants real pixels.
    W = (int)std::max(64L, std::lround(w * k));
    H = (int)std::max(64L, std::lround(h * k));
}

// How many training iterations pass between refreshes while the camera is
// still.
//
// Iterations rather than seconds, because a fixed interval in seconds spends a
// large share of a cheap dataset's training and a rounding error of a large
// one's. The count is sized from the ratio of the two measurements: a render
// that costs 8% of the steps it displaces is a viewport nobody notices, and
// the same 8% is a different number of steps on a 20 ms step than on a 200 ms
// one. Until both averages exist, the floor applies.
int ViewportPanel::idle_step_interval() const {
    constexpr double kBudget = 0.08;   // share of training time the viewport may take
    if (_render_secs <= 0.0 || _step_secs <= 0.0) return 20;
    return (int)std::clamp(std::ceil(_render_secs / (kBudget * _step_secs)),
                           15.0, 600.0);
}

void ViewportPanel::pump_engine(bool training, const ImVec2& avail, int step) {
    const double now = ImGui::GetTime();
    if (_shot_inflight) poll_capture();

    if (_pending && !_shot_inflight) {
        ViewResult res;
        if (_worker.try_get_result(_pending, res)) {
            _pending = 0;
            // Worker timing excludes frames when this panel was hidden.
            if (res.secs > 0) _render_secs = _render_secs > 0
                ? 0.8 * _render_secs + 0.2 * res.secs : res.secs;
            if (res.error.empty()) {
                upload(res);
                _last_error.clear();
                // Training moves the splats anyway; a still model is refined.
                _refining = res.refining && !training;
                if (_refining) _dirty = true;
                if (_tool_pick_inflight) {
                    _tool_pick_inflight = false;
                    _tool_pick_done = true;
                    _tool_pick_hit = res.pick_hit;
                    if (res.pick_hit) shared_point(res.pick_point, _tool_pick_at);
                } else if (res.pick_hit) {
                    float hit[3];
                    shared_point(res.pick_point, hit);
                    recenter_at(hit);
                }
            } else {
                _last_error = res.error;
            }
        }
    }

    int W = 0, H = 0;
    render_size(avail, W, H);
    if (W != _tex_w || H != _tex_h) _dirty = true;
    bool live = false;
    if (training && _auto_refresh) {
        if (_moving)
            live = true;
        else if (step >= 0)
            live = _last_render_step < 0 ||
                   step - _last_render_step >= idle_step_interval();
        else
            live = now - _last_submit > 1.0;   // no step to count: 1 Hz
    }
    bool want = _dirty || live;
    if (!_pending && _shot_done && !_shot_inflight) submit_capture();
    if (!_pending && want) {
        ViewRequest q;
        build_request(q, W, H);
        // Pick depth travels with the render result, without an extra pass.
        if (_tool_pick) {
            q.pick_px = std::clamp((int)(_tool_pick_uv[0] * (float)W), 0, W - 1);
            q.pick_py = std::clamp((int)(_tool_pick_uv[1] * (float)H), 0, H - 1);
            _tool_pick = false;
            _tool_pick_inflight = true;
        } else if (_dbl_pending) {
            q.pick_px = (int)(_dbl_u * (float)W);
            q.pick_py = (int)(_dbl_v * (float)H);
            _dbl_pending = false;
        }
        _pending = _worker.submit(q);
        _last_submit = now;
        _last_render_step = step;
        _dirty = false;
    }
}

void ViewportPanel::render_only(const ImVec2& avail) {
    note_motion(ImGui::GetTime());
    if (_mode == Mode::Hardware) {
        try { pump_hardware(int(std::clamp(avail.x,64.f,4096.f)), int(std::clamp(avail.y,64.f,4096.f))); }
        catch (const std::exception& e) { _last_error = e.what(); _hardware.destroy(); _mode = Mode::None; }
    }
    else if (_mode == Mode::Engine) pump_engine(false, avail, -1);
    else if (_mode == Mode::Preview) {
        int W, H;
        pump_preview(avail, W, H);
    }
}

void ViewportPanel::set_wipe(std::vector<WipeSource> sources, std::vector<float>* splits) {
    if (!splits || sources.size() < 2 ||
        splits->size() != (sources.size() == 4 ? 2 : sources.size() - 1)) {
        sources.clear();
        splits = nullptr;
    }
    bool changed = splits != _wipe_splits || sources.size() != _wipe_sources.size();
    if (!changed)
        for (size_t i = 0; i < sources.size(); ++i)
            changed |= sources[i].panel != _wipe_sources[i].panel;
    if (changed || !splits) _wipe_drag = -1;
    _wipe_sources = std::move(sources);
    _wipe_splits = splits;
}

void ViewportPanel::draw_wipe(const ImVec2& tl, const ImVec2& size) const {
    const ImVec2 br(tl.x + size.x, tl.y + size.y);
    const bool grid = _wipe_sources.size() == 4;
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->PushClipRect(tl, br, true);
    for (size_t i = 0; i < _wipe_sources.size(); ++i) {
        const float lo = grid ? (i & 1 ? (*_wipe_splits)[0] : 0.0f) :
                               (i == 0 ? 0.0f : (*_wipe_splits)[i - 1]);
        const float hi = grid ? (i & 1 ? 1.0f : (*_wipe_splits)[0]) :
                               (i == _wipe_splits->size() ? 1.0f : (*_wipe_splits)[i]);
        const float v0 = grid && (i & 2) ? (*_wipe_splits)[1] : 0.0f;
        const float v1 = grid && !(i & 2) ? (*_wipe_splits)[1] : 1.0f;
        const float left = tl.x + lo * size.x, right = tl.x + hi * size.x;
        const float top = tl.y + v0 * size.y, bottom = tl.y + v1 * size.y;
        const auto& source = _wipe_sources[i];
        if (i > 0) {
            const bool hardware = source.panel->_mode == Mode::Hardware;
            const bool preview = source.panel->_mode == Mode::Preview || hardware;
            const unsigned tex = hardware ? source.panel->_hardware_tex : preview ? source.panel->_preview_tex : source.panel->_tex;
            if (tex)
                dl->AddImage((ImTextureID)(intptr_t)tex, ImVec2(left, top), ImVec2(right, bottom),
                             ImVec2(lo, preview ? 1.0f - v0 : v0),
                             ImVec2(hi, preview ? 1.0f - v1 : v1));
        }
        const float m = px(8.0f), p = px(4.0f);
        const float label_width = right - left - 2.0f * (m + p);
        if (source.name.empty() || label_width < px(16.0f) || bottom - top < px(32.0f)) continue;
        const std::string label = elide_middle(source.name, label_width);
        const ImVec2 ts = ImGui::CalcTextSize(label.c_str());
        const bool align_right = grid ? (i & 1) != 0 : i + 1 == _wipe_sources.size();
        const ImVec2 at(align_right ? right - m - ts.x - p : left + m + p,
                        bottom - m - ts.y - p);
        dl->AddRectFilled(ImVec2(at.x - p, at.y - p), ImVec2(at.x + ts.x + p, at.y + ts.y + p),
                          IM_COL32(0, 0, 0, 160), p);
        dl->AddText(at, IM_COL32(255, 255, 255, 255), label.c_str());
    }
    // White edged in black, so it shows over a white backdrop as over a black one.
    const ImU32 edge = IM_COL32(0, 0, 0, 110), line = IM_COL32(255, 255, 255, 220);
    auto rule = [&](ImVec2 a, ImVec2 b) {
        dl->AddLine(a, b, edge, px(4.0f));
        dl->AddLine(a, b, line, px(2.0f));
    };
    auto knob = [&](ImVec2 c) {
        dl->AddCircleFilled(c, px(9.0f), edge, 24);
        dl->AddCircleFilled(c, px(8.0f), line, 24);
    };
    if (grid) {
        const ImVec2 cross(tl.x + (*_wipe_splits)[0] * size.x, tl.y + (*_wipe_splits)[1] * size.y);
        rule(ImVec2(cross.x, tl.y), ImVec2(cross.x, br.y));
        rule(ImVec2(tl.x, cross.y), ImVec2(br.x, cross.y));
        knob(cross);
    } else {
        for (float split : *_wipe_splits) {
            const float x = tl.x + split * size.x;
            rule(ImVec2(x, tl.y), ImVec2(x, br.y));
            knob(ImVec2(x, tl.y + size.y * 0.5f));
        }
    }
    dl->PopClipRect();
}

bool ViewportPanel::wipe_input(const ImVec2& tl, const ImVec2& size) {
    const ImGuiIO& io = ImGui::GetIO();
    const bool grid = _wipe_sources.size() == 4;
    int hot = -1;
    if (!_dragging && !_giz_down && !_interactor && ImGui::IsItemHovered()) {
        if (grid) {
            const bool vertical = std::fabs(io.MousePos.x - tl.x - (*_wipe_splits)[0] * size.x) <= px(8.0f);
            const bool horizontal = std::fabs(io.MousePos.y - tl.y - (*_wipe_splits)[1] * size.y) <= px(8.0f);
            hot = vertical && horizontal ? 2 : vertical ? 0 : horizontal ? 1 : -1;
        } else {
            float nearest = px(8.0f);
            for (size_t i = 0; i < _wipe_splits->size(); ++i) {
                const float distance = std::fabs(io.MousePos.x - tl.x - (*_wipe_splits)[i] * size.x);
                if (distance <= nearest) {
                    nearest = distance;
                    hot = (int)i;
                }
            }
        }
    }
    if (hot >= 0 && ImGui::IsMouseClicked(ImGuiMouseButton_Left)) _wipe_drag = hot;
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left)) _wipe_drag = -1;
    if (_wipe_drag >= 0) {
        const size_t i = (size_t)_wipe_drag;
        if (grid) {
            if (i != 1) (*_wipe_splits)[0] = std::clamp((io.MousePos.x - tl.x) / size.x, 0.0f, 1.0f);
            if (i != 0) (*_wipe_splits)[1] = std::clamp((io.MousePos.y - tl.y) / size.y, 0.0f, 1.0f);
        } else {
            const float lo = i == 0 ? 0.0f : (*_wipe_splits)[i - 1];
            const float hi = i + 1 == _wipe_splits->size() ? 1.0f : (*_wipe_splits)[i + 1];
            (*_wipe_splits)[i] = std::clamp((io.MousePos.x - tl.x) / size.x, lo, hi);
        }
    }
    const int active = _wipe_drag >= 0 ? _wipe_drag : hot;
    if (active >= 0)
        ImGui::SetMouseCursor(grid ? (active == 2 ? ImGuiMouseCursor_ResizeAll :
                                     active == 1 ? ImGuiMouseCursor_ResizeNS : ImGuiMouseCursor_ResizeEW) :
                                    ImGuiMouseCursor_ResizeEW);
    return _wipe_drag >= 0;
}

void ViewportPanel::draw_engine(bool training, const ImVec2& avail, int step) {
    pump_engine(training, avail, step);

    if (_tex && _tex_w > 0) {
        float ar_img = (float)_tex_w / (float)_tex_h;
        float ar_avail = avail.x / avail.y;
        ImVec2 size = ar_img > ar_avail
            ? ImVec2(avail.x, avail.x / ar_img)
            : ImVec2(avail.y * ar_img, avail.y);
        ImVec2 pad((avail.x - size.x) * 0.5f, (avail.y - size.y) * 0.5f);
        ImGui::SetCursorPos(ImVec2(ImGui::GetCursorPosX() + pad.x,
                                   ImGui::GetCursorPosY() + pad.y));
        ImGui::Image((ImTextureID)(intptr_t)_tex, size);
        const ImVec2 tl = ImGui::GetItemRectMin();
        handle_input(size.y);
        if (_wipe_splits) draw_wipe(tl, size);
        draw_overlays();
    } else {
        ImGui::Dummy(ImVec2(avail.x, avail.y * 0.4f));
        const char* line = _last_error.empty() ? msg::viewport_rendering.get()
                                               : _last_error.c_str();
        float tw = ImGui::CalcTextSize(line).x;
        ImGui::SetCursorPosX(std::max(0.0f, (ImGui::GetWindowWidth() - tw) * 0.5f));
        ui::TextDisabledRaw(line);
    }
    if (!_last_error.empty() && _tex)
        ui::TextColored(kErr, msg::viewport_render_error,
                        {_last_error});
}

}  // namespace gui
