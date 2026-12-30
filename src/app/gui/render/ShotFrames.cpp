#include "app/gui/render/ShotFrames.h"

#include "data/CameraMath.h"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace gui::render {

namespace {

constexpr double kPi = 3.14159265358979323846;

double smooth(double u) {
    u = std::clamp(u, 0.0, 1.0);
    return u * u * (3.0 - 2.0 * u);
}

struct Builder {
    const RenderProject& p;
    const Trajectory& tr;
    FrameRenderer& fr;
    const std::vector<int>& rt;

    int layer(int i) const { return i >= 0 && i < (int)rt.size() ? rt[(size_t)i] : -1; }
    int source_of(int runtime) const {
        for (int i = 0; i < (int)rt.size(); i++)
            if (rt[(size_t)i] == runtime) return i;
        return -1;
    }
    bool fx_frame(Transition kind, bool camera, int source, const FrameSpec& f, LayerFx& x);
    void side_effect(FrameSpec& f, LayerSpec& l, Transition kind, double u, bool in,
                     const float param[2], const float colour[3], bool camera, bool edge);
    FrameSpec build(double t, int W, int H, bool photo);
};

// The frame a 3D transition moves `source` in: the world's up, or the
// camera's -- down the picture for what falls, round its middle for what
// turns or ripples, about the view's own axis at the scene's depth.
bool Builder::fx_frame(Transition kind, bool camera, int source, const FrameSpec& f,
                             LayerFx& x) {
    SceneCore core;
    if (source < 0 || !fr.scene_core(source, core)) return false;
    for (int k = 0; k < 3; k++) x.centre[k] = core.centre[k];
    x.radius = core.radius;
    const bool seen = camera && transition_has_camera(kind);
    FxView view;
    if (seen) {
        const CameraState& cam = f.cam;
        double R[9];
        quat_to_matrix3(cam.rot, R);
        const double right[3] = {R[0], R[3], R[6]}, cup[3] = {R[1], R[4], R[7]},
                     back[3] = {R[2], R[5], R[8]};
        double depth = 0.0;
        for (int k = 0; k < 3; k++) depth -= (core.centre[k] - cam.pos[k]) * back[k];
        depth = std::max(depth, 0.5 * core.radius);
        if (kind == Transition::Spiral || kind == Transition::Ripple) {
            for (int k = 0; k < 3; k++) {
                x.centre[k] = cam.pos[k] - back[k] * depth;
                x.up[k] = kind == Transition::Spiral ? -back[k] : back[k];
                x.e1[k] = right[k];
                x.e2[k] = cup[k];
            }
        } else {
            for (int k = 0; k < 3; k++) {
                x.up[k] = cup[k];
                x.e1[k] = right[k];
                x.e2[k] = back[k];
            }
        }
        // What the picture takes in: only that is ordered, and the moves are
        // as wide as the picture at the scene's depth, so a long lens or a
        // camera up close still sees the change from its start.
        const double hx = 0.5 * std::min(lens_fov(cam.lens), 360.0) * kPi / 180.0;
        const double aspect = (double)std::max(f.height, 1) / std::max(f.width, 1);
        const bool pinhole = cam.lens.projection == Projection::Perspective;
        const bool ortho = cam.lens.projection == Projection::Orthographic;
        const double hy = pinhole || ortho ? std::atan(std::tan(hx) * aspect) : hx * aspect;
        for (int k = 0; k < 3; k++) {
            view.pos[k] = cam.pos[k];
            view.fwd[k] = -back[k];
            view.right[k] = right[k];
            view.up[k] = cup[k];
        }
        if (ortho) {
            view.orthographic = true;
            view.tx = 0.5 * cam.lens.ortho_distance / cam.lens.focal * 1.1;
            view.ty = view.tx * aspect;
        } else if (pinhole) {
            view.tx = std::tan(hx) * 1.1;
            view.ty = std::tan(hy) * 1.1;
        } else {
            view.cone = std::min(std::max(hx, hy) * 1.1, kPi);
        }
        const double a = std::clamp(std::min(hx, hy), 5.0 * kPi / 180.0, kPi / 3.0);
        const double radius = ortho ? std::min(view.tx, view.ty) / 1.1 : depth * std::tan(a);
        x.radius = std::clamp(radius, 0.05 * core.radius, core.radius);
    } else {
        double n = 0.0;
        for (int k = 0; k < 3; k++) n += p.up[k] * p.up[k];
        n = std::sqrt(std::max(n, 1e-24));
        for (int k = 0; k < 3; k++) x.up[k] = p.up[k] / n;
        // Any two across up, the same two every frame.
        double a[3] = {1, 0, 0};
        if (std::fabs(x.up[0]) > 0.9) { a[0] = 0; a[1] = 1; }
        double e1[3] = {a[1]*x.up[2] - a[2]*x.up[1], a[2]*x.up[0] - a[0]*x.up[2],
                        a[0]*x.up[1] - a[1]*x.up[0]};
        const double n1 = std::sqrt(e1[0]*e1[0] + e1[1]*e1[1] + e1[2]*e1[2]);
        for (int k = 0; k < 3; k++) x.e1[k] = e1[k] / std::max(n1, 1e-12);
        x.e2[0] = x.up[1]*x.e1[2] - x.up[2]*x.e1[1];
        x.e2[1] = x.up[2]*x.e1[0] - x.up[0]*x.e1[2];
        x.e2[2] = x.up[0]*x.e1[1] - x.up[1]*x.e1[0];
    }
    return fr.scene_quantiles(source, x.centre, x.up, x.e1, x.e2, x.q, seen ? &view : nullptr);
}


// A sweep's level when `k` of the elements are behind it, world frame: in
// step with the elements rather than the distance, so a far sky costs no
// more of it than the rest; led in and out past the first and the last.
double sweep_level(const LayerFx& x, double k) {
    const double base = x.centre[0]*x.up[0] + x.centre[1]*x.up[1] + x.centre[2]*x.up[2];
    const double span = std::max((double)(fx_quantile(x.q.qh, 0.98f) - fx_quantile(x.q.qh, 0.02f)),
                                 1e-9 * x.radius);
    constexpr double m = 0.06;
    const double kk = -m + k * (1.0 + 2.0 * m);
    if (kk < 0.0) return base + x.q.qh[0] + kk / m * 0.08 * span;
    if (kk > 1.0) return base + x.q.qh[kFxQuantiles - 1] + (kk - 1.0) / m * 0.08 * span;
    return base + fx_quantile(x.q.qh, (float)kk);
}

void set_sweep(LayerSpec& l, const LayerFx& x, double k, bool keep_below, float glow,
               const float colour[3]) {
    l.clip = keep_below ? 1 : 2;
    for (int d = 0; d < 3; d++) l.clip_n[d] = x.up[d];
    l.level = sweep_level(x, k);
    const double span = fx_quantile(x.q.qh, 0.98f) - fx_quantile(x.q.qh, 0.02f);
    l.glow = (float)(0.07 * std::max(span, 1e-9 * x.radius) * std::clamp(glow, 0.0f, 1.0f));
    for (int d = 0; d < 3; d++) l.glow_col[d] = colour[d];
}


// One layer's own way in or out, `u` through it, composited on its own
// (mode 3) with the whole change to itself. At the video's start or end
// (`edge`) a dip is from or into its colour.
void Builder::side_effect(FrameSpec& f, LayerSpec& l, Transition kind, double u, bool in,
                                const float param[2], const float colour[3], bool camera,
                                bool edge) {
    if (l.source < 0) return;
    const double v = in ? u : 1.0 - u;   // how much of it there is
    // Arriving from nothing, on its way at once rather than easing in.
    const double shown = in ? 1.0 - (1.0 - u) * (1.0 - u) : smooth(v);
    switch (kind) {
        case Transition::Cut:
            if (!in && u >= 1.0) l.source = -1;
            break;
        case Transition::Crossfade:
            l.opacity = (float)shown;
            break;
        case Transition::Dip: {
            for (int k = 0; k < 3; k++) f.tint[0][k] = colour[k];
            // From its colour at the start, into it at the end; elsewhere
            // through it, the model there from the middle on.
            const double amount = edge ? (in ? 1.0 - smooth(u) : smooth(u))
                                : u < 0.5 ? smooth(u * 2.0) : 1.0 - smooth(u * 2.0 - 1.0);
            f.tint[0][3] = (float)std::max((double)f.tint[0][3], amount);
            if (!edge && (in ? u < 0.5 : u >= 0.5)) l.opacity = 0.0f;
            break;
        }
        case Transition::Wipe: {
            const double ang = param[0] * kPi / 180.0;
            l.mask = 1;
            l.mask_t = (float)u;
            l.mask_out = !in;
            l.mask_dir[0] = (float)std::cos(ang);
            l.mask_dir[1] = (float)-std::sin(ang);
            l.mask_soft = std::max<float>(param[1], kMinTransitionSoftness);
            break;
        }
        case Transition::Iris:
            l.mask = 2;
            l.mask_t = (float)(in ? shown : smooth(u));
            l.mask_out = !in;
            l.mask_soft = std::max<float>(param[1], kMinTransitionSoftness);
            break;
        case Transition::Zoom: {
            // Arriving from far and smeared, or rushing past the camera; in
            // sight for all but the far end of it.
            const double z = std::clamp<float>(param[0], kMinTransitionZoom, kMaxTransitionZoom);
            const double r = 1.0 - v;
            l.zoom = (float)(in ? 1.0 / (1.0 + 2.0 * z * r * r) : 1.0 + 2.0 * z * r * r);
            l.zoom_blur = (float)(z * r);
            l.opacity = (float)smooth(std::clamp(v / 0.45, 0.0, 1.0));
            break;
        }
        case Transition::Grow:
            l.grow = (float)(0.02 + 0.98 * smooth(v));
            l.fade_in = (float)std::min(1.0, v * 2.5);
            break;
        default: {
            LayerFx x;
            if (!fx_frame(kind, camera, l.source, f, x)) {
                l.opacity = (float)shown;
                break;
            }
            if (kind == Transition::Sweep) {
                // The level passes it: what is left of it on the far side.
                const bool down = param[0] >= 0.5f;
                set_sweep(l, x, smooth(down ? 1.0 - u : u), in != down, param[1], colour);
                break;
            }
            x.kind = (int)kind;
            x.incoming = in;
            x.t = fx_solo_time((int)kind, in, (float)u, param);
            x.p[0] = param[0];
            x.p[1] = param[1];
            l.fx = x;
            break;
        }
    }
}

FrameSpec Builder::build(double t, int W, int H, bool photo) {
    FrameSpec f;
    f.cam = tr.at(t);
    f.width = W;
    f.height = H;
    for (int k = 0; k < 3; k++) f.up[k] = p.up[k];
    for (int k = 0; k < 3; k++) f.background[k] = p.background[k];
    f.backdrop = p.backdrop;
    f.image = p.background_image;
    f.image_heading = p.background_heading;
    f.image_axes = p.background_axes;
    f.transparent = p.output.kind != OutputKind::Video &&
                    p.output.format == ImageFormat::PngAlpha;

    // Which shot, and how far into its transition.
    std::vector<Shot> shots = p.shots;
    if (shots.empty()) shots.push_back(Shot{});
    const int n = (int)shots.size();
    // Shots name the project's models; the layers are the open ones. With no
    // shots it is the model on screen throughout.
    auto layer_of = [&](int i) {
        if (i < 0 || i >= n) return -1;
        return p.shots.empty() ? (fr.source_count() == 0 ? -1 : 0) : layer(shots[(size_t)i].source);
    };
    const ShotMix m = shot_mix(shots, t, p.duration());
    const Shot& sh = shots[(size_t)std::max(m.in, 0)];
    const int B = layer_of(m.in), A = layer_of(m.out);
    f.b.source = B;
    f.mix = 1.0f;
    if (m.own) {
        // Leaving its own way: each layer on its own, over its own time.
        f.mode = 3;
        f.a.source = A;
        if (m.in >= 0)
            side_effect(f, f.b, sh.transition, m.u_in, true, sh.param, sh.colour, sh.camera,
                        m.in == 0);
        if (m.out >= 0) {
            const ShotExit& e = shots[(size_t)m.out].exit;
            side_effect(f, f.a, e.transition, m.u_out, false, e.param, e.colour, e.camera,
                        m.out == n - 1);
        }
    } else if (m.u_in < 1.0 && (A < 0 || B < 0)) {
        // Nothing on one side, from the start or into a gap: the one there
        // has the whole change to itself, arriving or leaving.
        f.mode = 3;
        f.a.source = A;
        if (B >= 0)
            side_effect(f, f.b, sh.transition, m.u_in, true, sh.param, sh.colour, sh.camera,
                        m.in == 0);
        else
            side_effect(f, f.a, sh.transition, m.u_in, false, sh.param, sh.colour, sh.camera,
                        false);
    } else if (m.u_in < 1.0) {
        const double u = m.u_in;
        const float su = (float)smooth(u);
        switch (sh.transition) {
            case Transition::Crossfade:
                f.a.source = A;
                f.mix = su;
                break;
            case Transition::Dip:
                for (int k = 0; k < 3; k++) f.tint[0][k] = sh.colour[k];
                if (u < 0.5) { f.b.source = A; f.tint[0][3] = (float)smooth(u * 2.0); }
                else f.tint[0][3] = (float)(1.0 - smooth(u * 2.0 - 1.0));
                break;
            case Transition::Wipe: {
                // The edge travels this way across the picture, y down.
                const double ang = sh.param[0] * kPi / 180.0;
                f.a.source = A;
                f.mask = 1;
                f.mix = (float)u;
                f.wipe_dir[0] = (float)std::cos(ang);
                f.wipe_dir[1] = (float)-std::sin(ang);
                f.soft = std::max<float>(sh.param[1], kMinTransitionSoftness);
                break;
            }
            case Transition::Iris:
                f.a.source = A;
                f.mask = 2;
                f.mix = su;
                f.soft = std::max<float>(sh.param[1], kMinTransitionSoftness);
                break;
            case Transition::Zoom:
                f.a.source = A;
                f.mode = 2;
                f.mix = (float)u;
                f.zoom = std::clamp<float>(sh.param[0], kMinTransitionZoom, kMaxTransitionZoom);
                break;
            case Transition::Grow:
                f.a.source = A;
                f.mix = (float)smooth(std::min(1.0, u * 1.5));
                f.b.grow = (float)(0.02 + 0.98 * smooth(u));
                f.b.fade_in = (float)std::min(1.0, u * 2.5);
                break;
            default: {
                // In 3D, both in the incoming model's frame -- the outgoing
                // one's when nothing comes in. Until it is read, a crossfade.
                LayerFx x;
                if (!fx_frame(sh.transition, sh.camera, B >= 0 ? B : A, f, x)) {
                    f.a.source = A;
                    f.mix = su;
                    break;
                }
                f.mode = 1;
                f.a.source = A;
                f.mix = su;
                if (sh.transition == Transition::Sweep) {
                    // A level; the new model on one side of it, the old on
                    // the other, the band at the cut lit.
                    const bool down = sh.param[0] >= 0.5f;
                    const double k = smooth(down ? 1.0 - u : u);
                    set_sweep(f.a, x, k, down, sh.param[1], sh.colour);
                    set_sweep(f.b, x, k, !down, sh.param[1], sh.colour);
                    break;
                }
                for (int layer = 0; layer < 2; layer++) {
                    LayerFx& lx = layer ? f.b.fx : f.a.fx;
                    lx = x;
                    lx.kind = (int)sh.transition;
                    lx.incoming = layer == 1;
                    lx.t = (float)u;
                    lx.p[0] = sh.param[0];
                    lx.p[1] = sh.param[1];
                }
                break;
            }
        }
    }

    // Each model as the keys around this moment have it.
    for (LayerSpec* l : {&f.a, &f.b}) {
        if (l->source < 0) continue;
        p.look_at(source_of(l->source), t, tr.key_times(), l->style[0],
                         l->style[1], l->style_mix);
        l->variants = l->style_mix > 0.0f ? 2 : 1;
    }

    // The fades, over everything; a photo has none.
    if (!photo) {
        const double T = p.duration();
        auto fade = [&](const Fade& fd, double into) {
            if (fd.colour == FadeColour::None || fd.seconds <= 1e-6) return;
            const double amount = 1.0 - smooth(into / fd.seconds);
            if (amount <= 0.0) return;
            const float c = fd.colour == FadeColour::White ? 1.0f : 0.0f;
            if (amount > f.tint[1][3]) {
                f.tint[1][0] = f.tint[1][1] = f.tint[1][2] = c;
                f.tint[1][3] = (float)amount;
            }
        };
        fade(p.fade_in, t - (p.keys.empty() ? 0.0 : p.keys.front().time));
        fade(p.fade_out, T - t);
    }
    return f;
}
}  // namespace

FrameSpec frame_spec(const RenderProject& p, const Trajectory& tr, FrameRenderer& fr,
                     const std::vector<int>& rt, FocusTrack& track, double t, int W, int H,
                     bool photo) {
    FrameSpec f = Builder{p, tr, fr, rt}.build(t, W, H, photo);
    if (p.dof.on)
        f.views = lens_views(f.cam, aperture_radius(p.dof, f.cam.lens),
                             focus_at(p, f.cam, t, track), p.dof.samples);
    return f;
}

bool measure_focus(FocusTrack& track, FrameRenderer& fr, double wait) {
    using clock = std::chrono::steady_clock;
    const auto end = clock::now() + std::chrono::duration<double>(wait);
    auto left = [&] { return std::chrono::duration<double>(end - clock::now()).count(); };
    do {
        FocusRay r;
        if (!fr.depth_pending()) {
            if (!track.next(r)) return true;
            fr.request_depth(r);
        }
        double depth = 0.0;
        if (!fr.poll_depth(std::max(left(), 0.0), depth)) return false;
        track.answer(depth);
    } while (left() > 0.0);
    return track.done();
}

}  // namespace gui::render
