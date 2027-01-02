// FrameRenderer.cpp -- see FrameRenderer.h.

#include "app/gui/render/FrameRenderer.h"
#include "app/gui/render/Panorama.h"

#include "app/gui/render/TransitionFx.h"

#include "app/gui/GlLoader.h"
#include "checkpoint/BackgroundExport.h"
#include "checkpoint/SplatFormats.h"
#include "core/ColorSpace.h"
#include "core/HardwareThreads.h"
#include "data/CameraMath.h"
#include "engine/Engine.h"

#include <cstddef>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>

namespace gui::render {

namespace {

constexpr float kDeadOpacity = -30.0f;
// Pixels between the sky's ray samples; a sky is SH of degree <= 4.
constexpr int kSkyGridPx = 8;
constexpr int kSkyW = 1024, kSkyH = 512;
// Views averaged before a frame is worth showing.
constexpr int kFirstLook = 8;
// A depth probe: a few degrees around its ray, enough for a steady median.
constexpr int kProbePx = 32;
constexpr double kProbeFov = 3.0 * 3.14159265358979323846 / 180.0;
const char* const kModelNames[kNumProjections] = {"PINHOLE", "FISHEYE", "EQUISOLID",
                                                 "EQUIRECTANGULAR", "ORTHOGRAPHIC"};
const char* const kTierNames[3] = {"NONE", "OPENCV", "THIN_PRISM"};

template <size_t R>
BufferView<(int)R> tv(const std::vector<float>& v, const int64_t (&shape)[R]) {
    return BufferView<(int)R>(v.data(), 4, shape);
}

float logit(float p) {
    p = std::clamp(p, 1e-6f, 1.0f - 1e-6f);
    return std::log(p / (1.0f - p));
}
float sigmoid(float x) { return 1.0f / (1.0f + std::exp(-x)); }

// The camera in a model's normalized frame, row-major 3x4, OpenGL axes.
void camera_in(const CameraState& c, const spirula::Sim3& norm_to_world,
               float out[12]) {
    const spirula::Sim3 inv = norm_to_world.inverse();
    double R[9], p[3];
    quat_to_matrix3(c.rot, R);
    inv.apply(c.pos, p);
    for (int r = 0; r < 3; r++) {
        for (int k = 0; k < 3; k++) {
            double v = 0.0;
            for (int m = 0; m < 3; m++) v += inv.R[r*3+m] * R[m*3+k];
            out[r*4+k] = (float)v;
        }
        out[r*4+3] = (float)p[r];
    }
}

// lens_intrinsics with the camera's own shift of the picture.
void view_intrinsics(const CameraState& c, int W, int H, float out[4], double scale = 1.0) {
    lens_intrinsics(c.lens, W, H, out, scale);
    out[2] += (float)(c.shift[0] * W);
    out[3] += (float)(c.shift[1] * W);
}

// The focus check over a splat pass: no tint at the edge of what looks sharp,
// full at ten times that. `depth` is along the rays, times `scale` in the world.
void tint_unfocused(std::vector<uint8_t>& rgba, const std::vector<float>& depth, int W, int H,
                    const CameraState& c, double scale, double focus, double sharp) {
    static const float kNear[3] = {38.0f, 242.0f, 51.0f}, kFar[3] = {38.0f, 89.0f, 255.0f};
    float intr[4];
    view_intrinsics(c, W, H, intr);
    const bool plane = c.lens.projection == Projection::Perspective;
#pragma omp parallel for schedule(static) num_threads(spirula::omp_threads())
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++) {
            const size_t i = (size_t)y * W + x;
            if (depth[i] <= 0.0f) continue;
            double ray[3] = {0.0, 0.0, 1.0};
            if (plane)
                camhost::generate_ray((x + 0.5 - intr[2]) / intr[0], (y + 0.5 - intr[3]) / intr[1],
                                      0, std::clamp(c.lens.tier, 0, 2), c.lens.dist, ray);
            const double off = 1.0 / std::max(depth[i] * scale * ray[2], 1e-9) - 1.0 / focus;
            const float w = 0.75f * (float)std::clamp((std::fabs(off) / sharp - 1.0) / 9.0, 0.0, 1.0);
            const float* tint = off > 0.0 ? kNear : kFar;
            uint8_t* p = &rgba[i * 4];
            for (int k = 0; k < 3; k++)
                p[k] = (uint8_t)(p[k] * (1.0f - w) + tint[k] * (p[3] / 255.0f) * w + 0.5f);
        }
}

// The camera's rays in a panorama's frame, rows as camera_in's: `to_world`
// places the model whose axes the picture lies against.
void camera_in_panorama(const CameraState& c, const spirula::Sim3& to_world, PanoramaAxes axes,
                        const double up[3], double heading, float out[12]) {
    double up_model[3], rows[9], R[9];
    for (int k = 0; k < 3; k++)
        up_model[k] = to_world.R[k] * up[0] + to_world.R[3 + k] * up[1] + to_world.R[6 + k] * up[2];
    panorama_rows(axes, up_model, heading, rows);
    quat_to_matrix3(c.rot, R);
    for (int r = 0; r < 3; r++) {
        for (int k = 0; k < 3; k++) {
            double v = 0.0;
            for (int m = 0; m < 3; m++)
                for (int j = 0; j < 3; j++) v += rows[r * 3 + m] * to_world.R[j * 3 + m] * R[j * 3 + k];
            out[r * 4 + k] = (float)v;
        }
        out[r * 4 + 3] = 0.0f;
    }
}

// The world plane up.P = level, in a frame whose points reach the world
// through `to_world`: n.X = d, n in world units per frame unit.
void plane_in(const spirula::Sim3& to_world, const double up[3], double level,
              double n[3], double& d) {
    for (int k = 0; k < 3; k++)
        n[k] = to_world.s * (to_world.R[0*3+k]*up[0] + to_world.R[1*3+k]*up[1] +
                             to_world.R[2*3+k]*up[2]);
    d = level - (up[0]*to_world.t[0] + up[1]*to_world.t[1] + up[2]*to_world.t[2]);
}

const char* kCompVert = R"(#version 150
out vec2 v_uv;
void main() {
    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    v_uv = p;
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)";

// Premultiplied throughout. v_uv is GL's: (0,0) at the bottom left.
const char* kCompFrag = R"(#version 150
in vec2 v_uv;
uniform sampler2D u_a;
uniform sampler2D u_b;
uniform int u_has_a;
uniform int u_has_b;
uniform int u_flip_a;
uniform int u_flip_b;
uniform int u_mode;
uniform int u_mask;
uniform float u_mix;
uniform vec2 u_dir;
uniform float u_aspect;
uniform vec4 u_bg;
// Each layer's model's sky, equirectangular, and the camera's rotation into
// that model's frame by rows.
uniform sampler2D u_sky_a;
uniform sampler2D u_sky_b;
uniform int u_has_sky_a;
uniform int u_has_sky_b;
uniform vec3 u_ska0;
uniform vec3 u_ska1;
uniform vec3 u_ska2;
uniform vec3 u_skb0;
uniform vec3 u_skb1;
uniform vec3 u_skb2;
// Rays on a grid over the frame, rows top-down, GL camera axes; w = 1 where
// the lens has a ray.
uniform sampler2D u_rays;
uniform vec2 u_rays_n;
// The project's panorama, in both skies: it stays under a layer that fades.
uniform int u_pano;
vec4 ray_here() {
    vec2 g = vec2(v_uv.x, 1.0 - v_uv.y) * (u_rays_n - 1.0);
    return texture(u_rays, (g + 0.5) / u_rays_n);
}
// Premultiplied, transparent where the output is; 0 without a sky.
vec4 sky(int has, sampler2D t, vec3 r0, vec3 r1, vec3 r2, vec4 ray) {
    vec3 d = vec3(dot(r0, ray.xyz), dot(r1, ray.xyz), dot(r2, ray.xyz));
    if (has == 0 || ray.w <= 0.0 || dot(d, d) < 1e-12) return vec4(0.0);
    d = normalize(d);
    vec2 st = vec2(atan(d.x, d.z) / 6.28318530718 + 0.5,
                   0.5 - asin(clamp(d.y, -1.0, 1.0)) / 3.14159265359);
    return vec4(texture(t, st).rgb, 1.0) * (u_bg.a * min(ray.w, 1.0));
}
uniform vec4 u_tint0;
uniform vec4 u_tint1;
uniform float u_soft;
uniform float u_zoom;
// Mode 3, per layer: opacity, mask, its progress, its softness; the wipe's
// direction, the zoom and its blur; and whether the mask keeps the outside.
uniform vec4 u_la0;
uniform vec4 u_lb0;
uniform int u_lo0;
uniform vec4 u_la1;
uniform vec4 u_lb1;
uniform int u_lo1;
out vec4 frag;
vec4 fetch(sampler2D t, int flip, vec2 uv) {
    if (flip == 1) uv.y = 1.0 - uv.y;
    return texture(t, uv);
}
vec4 over(vec4 top, vec4 under) { return top + (1.0 - top.a) * under; }
// Magnified `scale` times about the middle and smeared outward by `blur`.
vec4 zoomed(sampler2D t, int flip, vec2 uv, float scale, float blur) {
    vec4 acc = vec4(0.0);
    for (int i = 0; i < 12; i++) {
        vec2 p = 0.5 + (uv - 0.5) / (scale * (1.0 + blur * float(i) / 11.0));
        if (all(greaterThanEqual(p, vec2(0.0))) && all(lessThanEqual(p, vec2(1.0))))
            acc += fetch(t, flip, p);
    }
    return acc / 12.0;
}
vec4 tint(vec4 c, vec4 t) {
    return t.a > 0.0 ? mix(c, vec4(t.rgb, 1.0), t.a) : c;
}
// How much of the picture a wipe (1) or an iris (2) at `m` lets through.
float mask_at(int kind, float m, float soft, vec2 dir) {
    vec2 img = vec2(v_uv.x, 1.0 - v_uv.y);
    float e = max(soft, 0.001);
    float s;
    if (kind == 1) {
        s = dot(img - 0.5, dir) + 0.5;
    } else {
        vec2 d = (img - 0.5) * vec2(u_aspect, 1.0);
        s = length(d) / (0.5 * sqrt(u_aspect * u_aspect + 1.0));
    }
    return 1.0 - smoothstep(m - e, m + e, s);
}
vec4 layer(sampler2D t, int has, int flip, vec4 la, vec4 lb, int keep_out, vec4 sk) {
    if (has == 0 || la.x <= 0.0) return vec4(0.0);
    vec4 c = lb.z != 1.0 || lb.w > 0.0 ? zoomed(t, flip, v_uv, lb.z, lb.w)
                                       : fetch(t, flip, v_uv);
    c = over(c, sk);
    int kind = int(la.y + 0.5);
    float m = kind == 0 ? 1.0 : mask_at(kind, la.z, la.w, lb.xy);
    if (kind != 0 && keep_out == 1) m = 1.0 - m;
    return c * (m * la.x);
}
void main() {
    vec4 ray = ray_here();
    vec4 sa = sky(u_has_sky_a, u_sky_a, u_ska0, u_ska1, u_ska2, ray);
    vec4 sb = sky(u_has_sky_b, u_sky_b, u_skb0, u_skb1, u_skb2, ray);
    vec4 bga = over(sa, u_bg);
    vec4 bgb = over(sb, u_bg);
    vec4 a = u_has_a == 1 ? fetch(u_a, u_flip_a, v_uv) : vec4(0.0);
    vec4 b = u_has_b == 1 ? fetch(u_b, u_flip_b, v_uv) : vec4(0.0);
    vec4 c;
    if (u_mode == 1) {
        c = over(over(b, a), mix(bga, bgb, u_mix));
    } else if (u_mode == 3) {
        vec4 base = u_pano == 1 ? over(sa, u_bg) : u_bg;
        c = over(layer(u_b, u_has_b, u_flip_b, u_la1, u_lb1, u_lo1, sb),
                 over(layer(u_a, u_has_a, u_flip_a, u_la0, u_lb0, u_lo0, sa), base));
    } else if (u_mode == 2) {
        // The old picture rushes past the camera, the new one arrives from far.
        float m = u_mix;
        float za = 1.0 + 2.0 * u_zoom * m * m;
        float zb = 1.0 / (1.0 + 2.0 * u_zoom * (1.0 - m) * (1.0 - m));
        vec4 ca = u_has_a == 1 ? zoomed(u_a, u_flip_a, v_uv, za, u_zoom * m) : vec4(0.0);
        vec4 cb = u_has_b == 1 ? zoomed(u_b, u_flip_b, v_uv, zb, u_zoom * (1.0 - m)) : vec4(0.0);
        c = mix(over(ca, bga), over(cb, bgb), smoothstep(0.3, 0.7, m));
    } else {
        float m = u_mix;
        vec2 img = vec2(v_uv.x, 1.0 - v_uv.y);
        float e = max(u_soft, 0.001);
        if (u_mask == 1) {
            // Along the wipe: 0 where it starts, 1 where it ends.
            float s = dot(img - 0.5, u_dir) + 0.5;
            m = 1.0 - smoothstep(u_mix - e, u_mix + e, s);
        } else if (u_mask == 2) {
            vec2 d = (img - 0.5) * vec2(u_aspect, 1.0);
            float r = length(d) / (0.5 * sqrt(u_aspect * u_aspect + 1.0));
            m = 1.0 - smoothstep(u_mix - e, u_mix + e, r);
        }
        c = mix(over(a, bga), over(b, bgb), m);
    }
    frag = tint(tint(c, u_tint0), u_tint1);
}
)";

// One texture, or two mixed; into a target the right way up for GL.
const char* kBlendFrag = R"(#version 150
in vec2 v_uv;
uniform sampler2D u_t0;
uniform sampler2D u_t1;
uniform int u_flip0;
uniform int u_flip1;
uniform int u_has1;
uniform float u_w;
out vec4 frag;
vec4 fetch(sampler2D t, int flip, vec2 uv) {
    if (flip == 1) uv.y = 1.0 - uv.y;
    return texture(t, uv);
}
void main() {
    vec4 a = fetch(u_t0, u_flip0, v_uv);
    vec4 b = u_has1 == 1 ? fetch(u_t1, u_flip1, v_uv) : a;
    frag = mix(a, b, u_w);
}
)";

// Premultiplied, display sRGB. A view on its way into the sum of them, or
// with u_count > 0 the mean of that many on its way back out.
const char* kMeanFrag = R"(#version 150
uniform sampler2D u_t;
uniform float u_count;
out vec4 frag;
void main() {
    vec4 c = texelFetch(u_t, ivec2(gl_FragCoord.xy), 0) / max(u_count, 1.0);
    // Light adds up; the curve is on the colour, not on its share of the pixel.
    vec3 s = c.a > 0.0 ? c.rgb / c.a : vec3(0.0);
    s = u_count > 0.0
        ? mix(12.92 * s, 1.055 * pow(s, vec3(1.0 / 2.4)) - 0.055, step(0.0031308, s))
        : mix(s / 12.92, pow((s + 0.055) / 1.055, vec3(2.4)), step(0.04045, s));
    frag = vec4(s * c.a, c.a);
}
)";

// A transition's frame carried into one whose points reach the world
// through `to_world`: a similarity, so the axes only turn and every length
// scales alike.
FxGeo fx_geo_in(const LayerFx& fx, const spirula::Sim3& to_world) {
    FxGeo g = fx.q;
    const spirula::Sim3 inv = to_world.inverse();
    double c[3], ax[3][3];
    inv.apply(fx.centre, c);
    inv.rotate(fx.up, ax[0]);
    inv.rotate(fx.e1, ax[1]);
    inv.rotate(fx.e2, ax[2]);
    float* out[3] = {g.up, g.e1, g.e2};
    for (int a = 0; a < 3; a++) {
        const double n = std::sqrt(ax[a][0]*ax[a][0] + ax[a][1]*ax[a][1] + ax[a][2]*ax[a][2]);
        for (int k = 0; k < 3; k++) out[a][k] = (float)(ax[a][k] / std::max(n, 1e-12));
    }
    const float k = (float)(1.0 / std::max(to_world.s, 1e-12));
    for (int i = 0; i < 3; i++) g.c[i] = (float)c[i];
    g.radius = (float)fx.radius * k;
    for (int i = 0; i < kFxQuantiles; i++) {
        g.qh[i] *= k;
        g.qa[i] *= k;
        g.qr[i] *= k;
    }
    return g;
}

double now_s() {
    return std::chrono::duration<double>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

GLuint compile_shader(GLenum type, const char* src) {
    GLuint sh = glx::CreateShader(type);
    glx::ShaderSource(sh, 1, &src, nullptr);
    glx::CompileShader(sh);
    GLint ok = 0;
    glx::GetShaderiv(sh, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glx::GetShaderInfoLog(sh, sizeof log, nullptr, log);
        std::fprintf(stderr, "[render] shader error: %s\n", log);
        glx::DeleteShader(sh);
        return 0;
    }
    return sh;
}

// `frag` run over the whole target; 0 when it does not build.
GLuint make_pass(const char* frag) {
    const GLuint vs = compile_shader(GL_VERTEX_SHADER, kCompVert);
    const GLuint fs = compile_shader(GL_FRAGMENT_SHADER, frag);
    GLuint prog = 0;
    if (vs && fs) {
        prog = glx::CreateProgram();
        glx::AttachShader(prog, vs);
        glx::AttachShader(prog, fs);
        glx::LinkProgram(prog);
        GLint ok = 0;
        glx::GetProgramiv(prog, GL_LINK_STATUS, &ok);
        if (!ok) { glx::DeleteProgram(prog); prog = 0; }
    }
    if (vs) glx::DeleteShader(vs);
    if (fs) glx::DeleteShader(fs);
    return prog;
}

}  // namespace


// The splats of one model host-side, for the effects that rewrite them per
// frame. The worker thread that renders the model is the only one to touch
// the scratch arrays.
struct FrameRenderer::SplatHost {
    int64_t n = 0;
    std::vector<float> means, scales, opacities;
    std::vector<float> op, sc, mn;      // what one frame uploads
    std::vector<float> base_op;         // what is put back after it
};

struct FrameRenderer::Slot {
    SourceView view;
    std::unique_ptr<RenderWorker> worker;
    std::unique_ptr<RenderWorker> probe;    // depths, made when first asked for
    std::unique_ptr<PreviewRenderer> gl;
    bool gl_failed = false;
    std::shared_ptr<SplatHost> host;
    std::thread loader;
    std::atomic<int> load_state{0};     // 0 not asked, 1 reading, 2 ready, 3 failed
    std::shared_ptr<const std::vector<uint8_t>> masked_for;
    // Its elements thinned, world frame, for the transitions: as of the
    // placement `pts_at`, with their SceneCore; and the last quantiles asked.
    std::vector<double> pts;
    spirula::Sim3 pts_at;
    bool pts_valid = false;
    SceneCore core;
    double q_key[22] = {};
    FxGeo q;
    bool q_valid = false;
    // Its sky, and the colour space it was made for ("" = not made yet).
    unsigned sky_tex = 0;
    std::string sky_for;

    ~Slot() {
        if (loader.joinable()) loader.join();
        if (worker) worker->stop();
        if (probe) probe->stop();
    }
};

namespace {
void drop_sky(unsigned& tex, std::string& made_for) {
    if (tex) { GLuint g = tex; glDeleteTextures(1, &g); tex = 0; }
    made_for.clear();
}
}  // namespace

FrameRenderer::FrameRenderer() = default;

FrameRenderer::~FrameRenderer() {
    for (auto& s : _slots)
        if (s->worker) s->worker->stop();
}

void FrameRenderer::destroy_gl() {
    for (auto& gl : _idle_previews) gl->destroy_gl();
    _idle_previews.clear();
    for (auto& s : _slots) {
        if (s->gl) s->gl->destroy_gl();
        drop_sky(s->sky_tex, s->sky_for);
    }
    if (_ray_tex) { GLuint g = _ray_tex; glDeleteTextures(1, &g); _ray_tex = 0; }
    reload_image();
    for (unsigned& t : _tex_pool)
        if (t) { GLuint g = t; glDeleteTextures(1, &g); t = 0; }
    _pool_w = _pool_h = 0;
    if (_blend_fbo) { GLuint f = _blend_fbo; glx::DeleteFramebuffers(1, &f); _blend_fbo = 0; }
    if (_blend_prog) { glx::DeleteProgram(_blend_prog); _blend_prog = 0; }
    if (_mean_prog) { glx::DeleteProgram(_mean_prog); _mean_prog = 0; }
    if (_fbo) { GLuint f = _fbo; glx::DeleteFramebuffers(1, &f); _fbo = 0; }
    if (_out_tex) { GLuint t = _out_tex; glDeleteTextures(1, &t); _out_tex = 0; }
    if (_vao) { GLuint v = _vao; glx::DeleteVertexArrays(1, &v); _vao = 0; }
    if (_prog) { glx::DeleteProgram(_prog); _prog = 0; }
    _out_w = _out_h = 0;
}

void FrameRenderer::set_sources(const std::vector<SourceView>& sources) {
    const bool same_count = sources.size() == _slots.size();
    bool rebuild = !same_count;
    for (size_t i = 0; same_count && i < sources.size(); i++)
        if (sources[i].key != _slots[i]->view.key) rebuild = true;
    if (!rebuild) {
        for (size_t i = 0; i < sources.size(); i++) {
            Slot& s = *_slots[i];
            if (s.view.alive != sources[i].alive) s.masked_for.reset();
            s.view = sources[i];
        }
        return;
    }
    _stage = Stage::Idle;
    _passes.clear();
    _probe = Probe();
    for (auto& s : _slots) {
        // Linking the preview shaders on every cut blocks the UI. Keep only
        // the programs, bounded by the number of simultaneous render slots.
        if (s->gl) {
            s->gl->clear_geometry();
            _idle_previews.push_back(std::move(s->gl));
        }
        drop_sky(s->sky_tex, s->sky_for);
    }
    _slots.clear();
    for (const SourceView& v : sources) {
        auto s = std::make_unique<Slot>();
        s->view = v;
        if (v.kind == SourceView::Splats && v.hooks.engine_mutex) {
            s->worker = std::make_unique<RenderWorker>();
            s->worker->start(v.cfg, v.hooks);
        }
        _slots.push_back(std::move(s));
    }
}

bool FrameRenderer::effects_ready(int source) {
    if (source < 0 || source >= (int)_slots.size()) return true;
    Slot& s = *_slots[(size_t)source];
    if (s.view.kind != SourceView::Splats) return true;
    const int st = s.load_state.load();
    if (st == 2 || st == 3) {
        if (s.loader.joinable()) s.loader.join();
        return true;
    }
    if (st == 0 && !s.view.file.empty()) {
        s.load_state = 1;
        const std::string file = s.view.file;
        Slot* sp = &s;
        s.loader = std::thread([sp, file] {
            try {
                spirula::SplatCloud c = spirula::read_splat(file, false);
                auto h = std::make_shared<SplatHost>();
                h->n = c.num;
                h->means = std::move(c.means);
                h->scales = std::move(c.scales);
                h->opacities = std::move(c.opacities);
                sp->host = std::move(h);
                sp->load_state = 2;
            } catch (const std::exception& e) {
                std::fprintf(stderr, "[render] %s\n", e.what());
                sp->load_state = 3;
            }
        });
    }
    return false;
}

bool FrameRenderer::scene_core(int source, SceneCore& out) {
    if (source < 0 || source >= (int)_slots.size()) return false;
    Slot& s = *_slots[(size_t)source];
    const spirula::Sim3 file_to_world = s.view.norm_to_world * s.view.file_to_norm;
    if (s.pts_valid && std::memcmp(&s.pts_at, &file_to_world, sizeof file_to_world) == 0) {
        out = s.core;
        return true;
    }
    std::vector<double> w;
    auto add = [&](const auto* p, int64_t n) {
        // Enough for every quantile a frame asks, cheap to sort per frame.
        const int64_t step = std::max<int64_t>(1, n / 40000);
        for (int64_t i = 0; i < n; i += step) {
            const double x[3] = {(double)p[i*3], (double)p[i*3+1], (double)p[i*3+2]};
            double q[3];
            file_to_world.apply(x, q);
            w.insert(w.end(), q, q + 3);
        }
    };
    switch (s.view.kind) {
        case SourceView::Splats:
            if (!effects_ready(source) || !s.host) return false;
            add(s.host->means.data(), s.host->n);
            break;
        case SourceView::Points:
            if (!s.view.ds) return false;
            add(s.view.ds->points.xyz.data(), s.view.ds->points.num());
            break;
        case SourceView::Mesh:
            if (!s.view.mesh || s.view.mesh->V.empty()) return false;
            add(s.view.mesh->V[0].data(), (int64_t)s.view.mesh->V.size());
            break;
    }
    const size_t m = w.size() / 3;
    if (!m) return false;
    // Every point counts the same, whatever its size or opacity: the centre
    // is the median, and what floats past four median distances is not the
    // scene. A trained scene keeps floaters and a sky far outside it.
    SceneCore st;
    std::vector<double> tmp(m);
    for (int d = 0; d < 3; d++) {
        for (size_t i = 0; i < m; i++) tmp[i] = w[i * 3 + d];
        std::nth_element(tmp.begin(), tmp.begin() + (ptrdiff_t)(m / 2), tmp.end());
        st.centre[d] = tmp[m / 2];
    }
    std::vector<double> dist(m);
    for (size_t i = 0; i < m; i++) {
        const double dx = w[i*3] - st.centre[0], dy = w[i*3+1] - st.centre[1],
                     dz = w[i*3+2] - st.centre[2];
        dist[i] = std::sqrt(dx*dx + dy*dy + dz*dz);
    }
    tmp = dist;
    std::nth_element(tmp.begin(), tmp.begin() + (ptrdiff_t)(m / 2), tmp.end());
    const double reach = 4.0 * tmp[m / 2];
    std::vector<double> core;
    for (size_t i = 0; i < m; i++)
        if (dist[i] <= reach) core.push_back(dist[i]);
    if (core.empty()) return false;
    const size_t k = std::min(core.size() - 1, (size_t)(0.9 * (double)(core.size() - 1)));
    std::nth_element(core.begin(), core.begin() + (ptrdiff_t)k, core.end());
    st.radius = std::max(core[k], 1e-9);
    s.pts = std::move(w);
    s.pts_at = file_to_world;
    s.pts_valid = true;
    s.q_valid = false;
    s.core = out = st;
    return true;
}

bool FrameRenderer::scene_quantiles(int source, const double centre[3], const double up[3],
                                    const double e1[3], const double e2[3], FxGeo& q,
                                    const FxView* view) {
    SceneCore core;
    if (!scene_core(source, core)) return false;
    Slot& s = *_slots[(size_t)source];
    double key[22] = {centre[0], centre[1], centre[2], up[0], up[1], up[2],
                      e1[0], e1[1], e1[2], e2[0], e2[1], e2[2]};
    if (view) {
        for (int k = 0; k < 3; k++) { key[12 + k] = view->pos[k]; key[15 + k] = view->fwd[k]; }
        key[18] = view->tx;
        key[19] = view->ty;
        key[20] = view->cone + 1.0;
        key[21] = view->orthographic ? 1.0 : 0.0;
    }
    if (s.q_valid && std::memcmp(key, s.q_key, sizeof key) == 0) {
        std::memcpy(q.qh, s.q.qh, sizeof q.qh);
        std::memcpy(q.qa, s.q.qa, sizeof q.qa);
        std::memcpy(q.qr, s.q.qr, sizeof q.qr);
        return true;
    }
    const size_t all = s.pts.size() / 3;
    // What the camera sees, when it sees enough to go by.
    std::vector<size_t> seen;
    if (view) {
        const double cos_cone = std::cos(view->cone);
        for (size_t i = 0; i < all; i++) {
            const double d[3] = {s.pts[i*3] - view->pos[0], s.pts[i*3+1] - view->pos[1],
                                 s.pts[i*3+2] - view->pos[2]};
            const double z = d[0]*view->fwd[0] + d[1]*view->fwd[1] + d[2]*view->fwd[2];
            if (view->cone > 0.0) {
                const double len = std::sqrt(d[0]*d[0] + d[1]*d[1] + d[2]*d[2]);
                if (z >= cos_cone * len) seen.push_back(i);
                continue;
            }
            if (z <= 0.0) continue;
            const double x = d[0]*view->right[0] + d[1]*view->right[1] + d[2]*view->right[2];
            const double y = d[0]*view->up[0] + d[1]*view->up[1] + d[2]*view->up[2];
            const double scale = view->orthographic ? 1.0 : z;
            if (std::fabs(x) <= view->tx * scale && std::fabs(y) <= view->ty * scale) seen.push_back(i);
        }
    }
    const bool subset = seen.size() >= 64;
    const size_t m = subset ? seen.size() : all;
    std::vector<float> h(m), a(m), r(m);
    for (size_t j = 0; j < m; j++) {
        const size_t i = subset ? seen[j] : j;
        const double d[3] = {s.pts[i*3] - centre[0], s.pts[i*3+1] - centre[1],
                             s.pts[i*3+2] - centre[2]};
        const double x1 = d[0]*e1[0] + d[1]*e1[1] + d[2]*e1[2];
        const double x2 = d[0]*e2[0] + d[1]*e2[1] + d[2]*e2[2];
        h[j] = (float)(d[0]*up[0] + d[1]*up[1] + d[2]*up[2]);
        a[j] = (float)x1;
        r[j] = (float)std::sqrt(x1*x1 + x2*x2);
    }
    auto table = [&](std::vector<float>& v, float* out) {
        std::sort(v.begin(), v.end());
        for (int i = 0; i < kFxQuantiles; i++)
            out[i] = v[(size_t)std::lround((double)i / (kFxQuantiles - 1) * (double)(m - 1))];
    };
    table(h, s.q.qh);
    table(a, s.q.qa);
    table(r, s.q.qr);
    std::memcpy(s.q_key, key, sizeof key);
    s.q_valid = true;
    std::memcpy(q.qh, s.q.qh, sizeof q.qh);
    std::memcpy(q.qa, s.q.qa, sizeof q.qa);
    std::memcpy(q.qr, s.q.qr, sizeof q.qr);
    return true;
}

std::string FrameRenderer::take_error() {
    std::string e;
    e.swap(_error);
    return e;
}

void FrameRenderer::request(const FrameSpec& f) {
    _spec = f;
    _stage = Stage::Rendering;
    _view = 0;
    _shown = false;
    start_view();
}

void FrameRenderer::start_view() {
    _passes.clear();
    for (int layer = 0; layer < 2; layer++) {
        const LayerSpec& l = layer ? _spec.b : _spec.a;
        if (l.source < 0 || l.source >= (int)_slots.size()) continue;
        for (int v = 0; v < std::clamp(l.variants, 1, 2); v++) {
            Pass p;
            p.layer = layer;
            p.variant = v;
            _passes.push_back(p);
        }
    }
    for (Pass& p : _passes) submit(p);
}

void FrameRenderer::submit(Pass& p) {
    if (p.id || p.ready) return;
    const LayerSpec& l = p.layer ? _spec.b : _spec.a;
    Slot& s = *_slots[(size_t)l.source];
    if (s.view.kind != SourceView::Splats) return;       // drawn in poll()
    if (!s.worker) { p.ready = true; return; }
    for (const Pass& o : _passes) {
        const LayerSpec& ol = o.layer ? _spec.b : _spec.a;
        if (&o != &p && ol.source == l.source && o.id && !o.ready) return;   // its turn comes
    }
    const SourceStyle& style = l.style[std::clamp(p.variant, 0, 1)];
    const CameraState& c = _spec.views.empty() ? _spec.cam : _spec.views[(size_t)_view];
    ViewRequest q;
    camera_in(c, s.view.norm_to_world, q.c2w);
    float intr[4];
    view_intrinsics(c, _spec.width, _spec.height, intr, s.view.norm_to_world.s);
    q.fx = intr[0]; q.fy = intr[1]; q.cx = intr[2]; q.cy = intr[3];
    q.W = _spec.width;
    q.H = _spec.height;
    const int proj = std::clamp((int)c.lens.projection, 0, kNumProjections - 1);
    q.model = kModelNames[proj];
    const int tier = proj >= 3 ? 0 : std::clamp(c.lens.tier, 0, 2);
    q.distortion = kTierNames[tier];
    for (int k = 0; k < 8; k++) q.dist[k] = tier ? c.lens.dist[k] : 0.0f;
    q.raw = true;
    q.depth = _spec.focus > 0.0 && _spec.sharp > 0.0;
    // The composite below puts this frame over its own backdrop, so the
    // engine draws no background: a sky here would be blended in twice.
    q.bg_mode = 3;
    q.primitive = resolve_primitive(style.primitive, s.view.cfg.primitive, c.lens, _spec.width,
                                    _spec.height);
    q.sh_degree = style.sh_degree;

    const float scale = l.grow * style.splat_scale;
    const float opacity = scale > 0 ? l.fade_in * style.splat_opacity : 0.0f;
    const bool effect = scale != 1.0f || opacity != 1.0f || l.clip != 0 || l.fx.kind != 0;
    const bool styled = style.splat_scale != 1.0f || style.splat_opacity != 1.0f;
    const bool ready = effect && effects_ready(l.source);
    if (styled && !ready) return;  // collect() retries once the model is read.
    if (styled && !s.host) _error = "could not read splat attributes for size and opacity";
    if (ready && s.host) {
        std::shared_ptr<SplatHost> h = s.host;
        const int slot = s.view.cfg.scene_slot;
        std::shared_ptr<const std::vector<uint8_t>> alive = s.view.alive;
        // The cut in the file's own coordinates, where the means are.
        double n[3] = {0, 0, 1}, d = 0.0;
        if (l.clip) {
            plane_in(s.view.norm_to_world * s.view.file_to_norm, l.clip_n, l.level, n, d);
            if (l.clip == 2) { for (double& v : n) v = -v; d = -d; }
        }
        const float log_grow = std::log(std::max(scale, 1e-4f));
        const float fade = std::max(opacity, 0.0f);
        const int clip = l.clip;
        const double band = std::max((double)l.glow, 1e-9);
        const LayerFx fx = l.fx;
        const FxGeo geo = fx_geo_in(fx, s.view.norm_to_world * s.view.file_to_norm);
        q.before_render = [h, slot, alive, n0 = n[0], n1 = n[1], n2 = n[2], d,
                           log_grow, fade, clip, band, fx, geo] {
            const int64_t N = h->n;
            h->op.resize((size_t)N);
            h->sc.resize((size_t)N * 3);
            h->base_op.resize((size_t)N);
            if (fx.kind) h->mn.resize((size_t)N * 3);
            const uint8_t* live = alive && (int64_t)alive->size() == N ? alive->data() : nullptr;
#pragma omp parallel for schedule(static) num_threads(spirula::omp_threads())
            for (int64_t i = 0; i < N; i++) {
                const bool dead = live && !live[i];
                const float o = dead ? kDeadOpacity : h->opacities[(size_t)i];
                h->base_op[(size_t)i] = o;
                float keep = fade;
                if (clip) {
                    const float* p = &h->means[(size_t)i * 3];
                    const double sgn = n0 * p[0] + n1 * p[1] + n2 * p[2] - d;
                    // Soft over a band: a splat straddling the cut fades.
                    keep *= (float)std::clamp(-sgn / band, 0.0, 1.0);
                }
                float grow = log_grow;
                if (fx.kind) {
                    const float* p = &h->means[(size_t)i * 3];
                    float r1, r2, dp[3], a, sz;
                    fx_random((uint32_t)i, r1, r2);
                    fx_apply(fx.kind, fx.incoming, fx.t, fx.p, geo, p, r1, r2, dp, a, sz);
                    for (int k = 0; k < 3; k++) h->mn[(size_t)i * 3 + k] = p[k] + dp[k];
                    keep *= std::clamp(a, 0.0f, 1.0f);
                    grow += std::log(std::max(sz, 1e-3f));
                }
                h->op[(size_t)i] = dead || keep <= 0.0f
                                       ? kDeadOpacity
                                       : (keep == 1.0f ? o : logit(sigmoid(o) * keep));
                for (int k = 0; k < 3; k++)
                    h->sc[(size_t)i * 3 + k] = h->scales[(size_t)i * 3 + k] + grow;
            }
            engine_scene_update(slot, "opacities", tv(h->op, {N, 1}));
            engine_scene_update(slot, "scales", tv(h->sc, {N, 3}));
            if (fx.kind) engine_scene_update(slot, "means", tv(h->mn, {N, 3}));
        };
        q.after_render = [h, slot, moved = fx.kind != 0] {
            const int64_t N = h->n;
            engine_scene_update(slot, "opacities", tv(h->base_op, {N, 1}));
            engine_scene_update(slot, "scales", tv(h->scales, {N, 3}));
            if (moved) engine_scene_update(slot, "means", tv(h->means, {N, 3}));
        };
    }
    p.id = s.worker->submit(q);
    p.sent = now_s();
}

bool FrameRenderer::ensure_gl(Slot& s) {
    if (s.gl || s.gl_failed) return !s.gl_failed;
    if (_idle_previews.empty()) s.gl = std::make_unique<PreviewRenderer>();
    else {
        s.gl = std::move(_idle_previews.back());
        _idle_previews.pop_back();
    }
    bool ok = false;
    if (s.view.kind == SourceView::Points && s.view.ds && s.view.post)
        ok = s.gl->build(*s.view.ds, *s.view.post);
    else if (s.view.kind == SourceView::Mesh && s.view.mesh)
        ok = s.gl->build(*s.view.mesh, s.view.mesh_t2n);
    if (!ok) {
        s.gl_failed = true;
        s.gl->destroy_gl();
        s.gl.reset();
    }
    return ok;
}

void FrameRenderer::request_depth(const FocusRay& r) {
    _probe = Probe();
    _probe.asked = true;
    _probe.ray = r;
    if (r.source < 0 || r.source >= (int)_slots.size()) return;
    Slot& s = *_slots[(size_t)r.source];
    const spirula::Sim3& to_world = s.view.norm_to_world;
    if (s.view.kind != SourceView::Splats) {
        const spirula::Sim3 inv = to_world.inverse();
        double o[3], d[3];
        inv.apply(r.pos, o);
        inv.rotate(r.dir, d);
        const float ro[3] = {(float)o[0], (float)o[1], (float)o[2]};
        const float rd[3] = {(float)d[0], (float)d[1], (float)d[2]};
        if (ensure_gl(s))
            _probe.depth = to_world.s * surface_depth(s.gl->look_along(ro, rd), !s.gl->has_mesh());
        return;
    }
    if (!s.view.hooks.engine_mutex) return;
    if (!s.probe) {
        s.probe = std::make_unique<RenderWorker>();
        s.probe->start(s.view.cfg, s.view.hooks);
    }
    CameraState c;
    double target[3];
    for (int k = 0; k < 3; k++) {
        c.pos[k] = r.pos[k];
        target[k] = r.pos[k] + r.dir[k];
    }
    const double up[3] = {0, 0, 1};
    aim_rotation(c.pos, target, up, 0.0, c.rot);
    ViewRequest q;
    camera_in(c, to_world, q.c2w);
    q.W = q.H = kProbePx;
    q.fx = q.fy = (float)(0.5 * kProbePx / std::tan(0.5 * kProbeFov));
    q.cx = q.cy = 0.5f * kProbePx;
    q.raw = q.depth = true;
    q.bg_mode = 3;
    q.sh_degree = 0;
    _probe.id = s.probe->submit(q);
}

bool FrameRenderer::poll_depth(double wait, double& out) {
    if (_probe.id) {
        const Slot& s = *_slots[(size_t)_probe.ray.source];
        ViewResult res;
        if (!s.probe->take_result(_probe.id, res, wait)) return false;
        _probe.depth = surface_depth(std::move(res.depth), false) * s.view.norm_to_world.s;
    }
    out = _probe.depth;
    _probe = Probe();
    return true;
}

unsigned FrameRenderer::draw_gl_layer(Slot& s, const LayerSpec& l,
                                      const SourceStyle& style) {
    if (!ensure_gl(s)) return 0;
    const CameraState& c = _spec.cam;
    float c2w[12];
    camera_in(c, s.view.norm_to_world, c2w);
    float view[16];
    for (int r = 0; r < 3; r++) {
        const float ax = c2w[0*4 + r], ay = c2w[1*4 + r], az = c2w[2*4 + r];
        view[r*4 + 0] = ax;
        view[r*4 + 1] = ay;
        view[r*4 + 2] = az;
        view[r*4 + 3] = -(ax*c2w[3] + ay*c2w[7] + az*c2w[11]);
    }
    view[12] = view[13] = view[14] = 0.0f;
    view[15] = 1.0f;
    const int W = _spec.width, H = _spec.height;
    float intr[4];
    lens_intrinsics(c.lens, W, H, intr, s.view.norm_to_world.s);

    PreviewStyle ps;
    ps.camera_opacity = style.camera_opacity;
    ps.transparent = true;
    ps.point_shape = (int)style.point_style;
    ps.point_px = style.point_px * (float)H / 1080.0f * l.grow;
    if (!style.subpixel || style.point_style == PointStyle::Sphere)
        ps.point_px = std::max(ps.point_px, 1.0f);
    ps.point_radius = style.sphere_radius * l.grow;
    if (style.point_style == PointStyle::Sphere && style.sphere_radius == 0.0f)
        ps.point_px = 0.0f;
    const int proj = std::clamp((int)c.lens.projection, 0, kNumProjections - 1);
    ps.tier = proj >= 3 ? 0 : std::clamp(c.lens.tier, 0, 2);
    for (int k = 0; k < 8; k++) ps.dist[k] = ps.tier ? c.lens.dist[k] : 0.0f;
    ps.shift[0] = (float)(2.0 * c.shift[0]);
    ps.shift[1] = (float)(-2.0 * c.shift[1] * W / H);
    if (l.clip) {
        double n[3], d;
        plane_in(s.view.norm_to_world, l.clip_n, l.level, n, d);
        if (l.clip == 2) { for (double& v : n) v = -v; d = -d; }
        for (int k = 0; k < 3; k++) ps.plane[k] = (float)n[k];
        ps.plane[3] = (float)d;
        ps.clip = true;
        ps.glow = l.glow;
    }
    for (int k = 0; k < 3; k++) ps.glow_col[k] = l.glow_col[k];
    if (l.fx.kind) {
        ps.fx = l.fx.kind;
        ps.fx_in = l.fx.incoming;
        ps.fx_t = l.fx.t;
        ps.fx_p[0] = l.fx.p[0];
        ps.fx_p[1] = l.fx.p[1];
        ps.fx_geo = fx_geo_in(l.fx, s.view.norm_to_world);
    }
    s.gl->set_mesh_display(style.shade, style.flat, style.colour);
    const float dist = (float)std::sqrt(c2w[3]*c2w[3] + c2w[7]*c2w[7] + c2w[11]*c2w[11]);
    const float target[3] = {0, 0, 0};
    return s.gl->render(W, H, view, (PreviewProjection)proj,
                        intr[0] / (0.5f * W), intr[1] / (0.5f * H),
                        std::max(2.0f, dist), std::max(dist, 0.05f), target,
                        style.cameras, style.camera_scale, false, &ps);
}

unsigned FrameRenderer::target(int index) {
    const int W = _spec.width, H = _spec.height;
    if (W != _pool_w || H != _pool_h) {
        for (unsigned& t : _tex_pool)
            if (t) { GLuint g = t; glDeleteTextures(1, &g); t = 0; }
        _pool_w = W;
        _pool_h = H;
    }
    unsigned& t = _tex_pool[std::clamp(index, 0, (int)kPoolSize - 1)];
    if (!t) {
        GLuint g = 0;
        glGenTextures(1, &g);
        t = g;
        glBindTexture(GL_TEXTURE_2D, g);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        const bool sum = index == kSumTex;
        glTexImage2D(GL_TEXTURE_2D, 0, sum ? GL_RGBA32F : GL_RGBA, W, H, 0, GL_RGBA,
                     sum ? GL_FLOAT : GL_UNSIGNED_BYTE, nullptr);
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    return t;
}

bool FrameRenderer::poll(double wait) {
    const double until = now_s() + wait;
    while (_stage == Stage::Rendering && collect(std::max(0.0, until - now_s()))) {
        std::vector<Pass> passes;
        passes.swap(_passes);
        const int views = (int)_spec.views.size();
        if (views) _spec.cam = _spec.views[(size_t)_view];
        // The next view renders while this one is drawn.
        const int done = ++_view;
        if (done < views) start_view();
        draw_layers(passes);
        if (!ensure_compositor()) {
            _error = "compositor unavailable (OpenGL 3.2 required)";
        } else if (views) {
            bind_target(target(kViewTex));
            composite();
            add_view(done, done >= std::min(kFirstLook, views));
        } else {
            ensure_output();
            bind_target(_out_tex);
            composite();
            _shown = true;
        }
        if (done < views) {
            // Drawing is only queued until here; `wait` is the GPU's time too.
            glFinish();
            if (now_s() >= until) return false;
            continue;
        }
        _stage = Stage::Idle;
        _done++;
        return true;
    }
    return false;
}

// The splat passes: takes what came back, and sends the next of each worker.
bool FrameRenderer::collect(double wait) {
    bool waiting = false;
    for (size_t i = 0; i < _passes.size(); i++) {
        Pass& p = _passes[i];
        const LayerSpec& l = p.layer ? _spec.b : _spec.a;
        Slot& s = *_slots[(size_t)l.source];
        if (s.view.kind != SourceView::Splats || p.ready) continue;
        if (!p.id) submit(p);
        if (p.ready) continue;
        if (!p.id) { waiting = true; continue; }
        ViewResult res;
        const bool got = s.worker->take_result(p.id, res, wait);
        if (!got) {
            // A render that never comes back would hold the frame forever.
            if (now_s() - p.sent > 60.0) {
                if (_error.empty()) _error = "a splat render did not come back";
                p.ready = true;
            } else {
                waiting = true;
            }
            continue;
        }
        p.ready = true;
        if (!res.error.empty() || res.rgba8.empty()) {
            if (_error.empty()) _error = res.error;
        } else {
            if (res.depth.size() * 4 == res.rgba8.size())
                tint_unfocused(res.rgba8, res.depth, res.W, res.H, _spec.cam,
                               s.view.norm_to_world.s, _spec.focus, _spec.sharp);
            p.tex = target(kPassTex + (int)i);
            glBindTexture(GL_TEXTURE_2D, p.tex);
            glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, res.W, res.H, 0, GL_RGBA,
                         GL_UNSIGNED_BYTE, res.rgba8.data());
            glBindTexture(GL_TEXTURE_2D, 0);
            p.flip = true;
        }
        for (Pass& o : _passes)
            if (!o.id && !o.ready) submit(o);
    }
    return !waiting;
}

void FrameRenderer::draw_layers(std::vector<Pass>& passes) {
    // Points and meshes, drawn now and kept, since the next draw of the same
    // model reuses its renderer's target.
    for (size_t i = 0; i < passes.size(); i++) {
        Pass& p = passes[i];
        const LayerSpec& l = p.layer ? _spec.b : _spec.a;
        Slot& s = *_slots[(size_t)l.source];
        if (s.view.kind == SourceView::Splats) continue;
        const unsigned t = draw_gl_layer(s, l, l.style[std::clamp(p.variant, 0, 1)]);
        if (t) {
            p.tex = target(kPassTex + (int)i);
            blend(t, false, 0, false, 0.0f, p.tex);
            p.flip = false;
        }
    }
    // Each layer: its one look, or its two mixed.
    for (int layer = 0; layer < 2; layer++) {
        _layer_tex[layer] = 0;
        _layer_flip[layer] = false;
        const Pass* v[2] = {nullptr, nullptr};
        for (const Pass& p : passes)
            if (p.layer == layer && p.tex) v[std::clamp(p.variant, 0, 1)] = &p;
        const LayerSpec& l = layer ? _spec.b : _spec.a;
        if (v[0] && v[1]) {
            _layer_tex[layer] = target(kLayerTex + layer);
            blend(v[0]->tex, v[0]->flip, v[1]->tex, v[1]->flip, l.style_mix, _layer_tex[layer]);
            _layer_flip[layer] = false;
        } else if (v[0] || v[1]) {
            const Pass* one = v[0] ? v[0] : v[1];
            _layer_tex[layer] = one->tex;
            _layer_flip[layer] = one->flip;
        }
    }
}

void FrameRenderer::bind_target(unsigned tex) {
    if (!_blend_fbo) {
        GLuint f = 0;
        glx::GenFramebuffers(1, &f);
        _blend_fbo = f;
    }
    glx::BindFramebuffer(GL_FRAMEBUFFER, _blend_fbo);
    glx::FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    glViewport(0, 0, _spec.width, _spec.height);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
}

void FrameRenderer::add_view(int done, bool show) {
    if (show) ensure_output();
    glx::UseProgram(_mean_prog);
    glx::ActiveTexture(GL_TEXTURE0);
    glx::Uniform1i(_mu[0], 0);
    glx::BindVertexArray(_vao);
    for (int out = 0; out < (show ? 2 : 1); out++) {
        bind_target(out ? _out_tex : target(kSumTex));
        // The first view replaces what the last frame left in the sum.
        if (!out && done > 1) {
            glEnable(GL_BLEND);
            glBlendFunc(GL_ONE, GL_ONE);
        }
        glBindTexture(GL_TEXTURE_2D, target(out ? kSumTex : kViewTex));
        glx::Uniform1f(_mu[1], out ? (float)done : 0.0f);
        glDrawArrays(GL_TRIANGLES, 0, 3);
    }
    glDisable(GL_BLEND);
    glx::BindVertexArray(0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glx::UseProgram(0);
    glx::BindFramebuffer(GL_FRAMEBUFFER, 0);
    _shown = _shown || show;
}

void FrameRenderer::blend(unsigned a, bool flip_a, unsigned b, bool flip_b, float w,
                          unsigned dst) {
    if (!ensure_compositor() || !_blend_prog) return;
    bind_target(dst);
    glx::UseProgram(_blend_prog);
    glx::ActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, a);
    glx::ActiveTexture(GL_TEXTURE0 + 1);
    glBindTexture(GL_TEXTURE_2D, b ? b : a);
    glx::Uniform1i(_bu[0], 0);
    glx::Uniform1i(_bu[1], 1);
    glx::Uniform1i(_bu[2], flip_a ? 1 : 0);
    glx::Uniform1i(_bu[3], flip_b ? 1 : 0);
    glx::Uniform1i(_bu[4], b ? 1 : 0);
    glx::Uniform1f(_bu[5], w);
    glx::BindVertexArray(_vao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glx::BindVertexArray(0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glx::ActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, 0);
    glx::UseProgram(0);
    glx::BindFramebuffer(GL_FRAMEBUFFER, 0);
}

bool FrameRenderer::ensure_compositor() {
    if (_prog) return true;
    if (!glx::init()) return false;
    _prog = make_pass(kCompFrag);
    if (!_prog) return false;
    const char* names[] = {"u_a", "u_b", "u_has_a", "u_has_b", "u_flip_a",
                           "u_flip_b", "u_mode", "u_mask", "u_mix", "u_dir",
                           "u_aspect", "u_bg", "u_tint0", "u_tint1", "u_soft", "u_zoom",
                           "u_la0", "u_lb0", "u_lo0", "u_la1", "u_lb1", "u_lo1",
                           "u_sky_a", "u_sky_b", "u_has_sky_a", "u_has_sky_b",
                           "u_ska0", "u_ska1", "u_ska2", "u_skb0", "u_skb1", "u_skb2",
                           "u_rays", "u_rays_n", "u_pano"};
    for (int i = 0; i < 35; i++) _u[i] = glx::GetUniformLocation(_prog, names[i]);
    GLuint vao = 0;
    glx::GenVertexArrays(1, &vao);
    _vao = vao;
    _blend_prog = make_pass(kBlendFrag);
    _mean_prog = make_pass(kMeanFrag);
    if (_mean_prog) {
        _mu[0] = glx::GetUniformLocation(_mean_prog, "u_t");
        _mu[1] = glx::GetUniformLocation(_mean_prog, "u_count");
    }
    const char* bnames[] = {"u_t0", "u_t1", "u_flip0", "u_flip1", "u_has1", "u_w"};
    for (int i = 0; _blend_prog && i < 6; i++) _bu[i] = glx::GetUniformLocation(_blend_prog, bnames[i]);
    return true;
}

unsigned FrameRenderer::sky_of(int source) {
    if (source < 0 || source >= (int)_slots.size()) return 0;
    Slot& s = *_slots[(size_t)source];
    const SourceView& v = s.view;
    if (v.kind != SourceView::Splats || v.file.empty()) return 0;
    const std::string key = v.gamut + "|" + std::to_string(v.transfer) + (v.linear ? "|1" : "|0");
    if (s.sky_for == key) return s.sky_tex;
    drop_sky(s.sky_tex, s.sky_for);
    s.sky_for = key;
    // The checkpoint's own colour metadata is ignored: the splats beside it
    // are drawn in the viewer's colour space, and so is the viewer's sky.
    int file_transfer = 0;
    bool file_linear = false;
    ckpt::Skybox sky;
    if (!ckpt::load_skybox(std::filesystem::path(v.file).parent_path(), sky, file_transfer,
                           file_linear))
        return 0;
    const bool convert = v.linear || v.transfer != (int)colorspace::Transfer::Srgb ||
                         !v.gamut.empty();
    const colorspace::Mat3 m = colorspace::gamut_to_rec709(v.gamut);
    std::vector<uint8_t> rgb;
    if (!ckpt::render_skybox_equirectangular(sky, kSkyW, kSkyH, rgb, v.transfer, v.linear,
                                             convert ? m.data() : nullptr))
        return 0;
    GLuint t = 0;
    glGenTextures(1, &t);
    s.sky_tex = t;
    glBindTexture(GL_TEXTURE_2D, t);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, kSkyW, kSkyH, 0, GL_RGB, GL_UNSIGNED_BYTE, rgb.data());
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glBindTexture(GL_TEXTURE_2D, 0);
    return s.sky_tex;
}

// The two layers share one texture when their tone curves agree.
unsigned FrameRenderer::image_of(int layer, int transfer, ckpt::SkyImageFrame& frame) {
    const std::string key = _spec.image + "|" + std::to_string(transfer);
    Panorama& mine = _pano[layer];
    const Panorama& other = _pano[1 - layer];
    if (mine.key == key || other.key == key) {
        const Panorama& p = mine.key == key ? mine : other;
        frame = p.frame;
        return p.tex;
    }
    if (mine.tex) {
        GLuint t = mine.tex;
        glDeleteTextures(1, &t);
        mine.tex = 0;
    }
    mine.key = key;
    std::vector<uint8_t> rgb;
    int w = 0, h = 0;
    _image_for = _spec.image;
    _image_error = load_panorama(_spec.image, transfer, rgb, w, h, &mine.frame);
    frame = mine.frame;
    if (!_image_error.empty()) return 0;
    GLint max_side = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &max_side);
    while (max_side > 0 && (w > max_side || h > max_side)) halve(rgb, w, h);
    GLuint t = 0;
    glGenTextures(1, &t);
    mine.tex = t;
    glBindTexture(GL_TEXTURE_2D, t);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, w, h, 0, GL_RGB, GL_UNSIGNED_BYTE, rgb.data());
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glBindTexture(GL_TEXTURE_2D, 0);
    return mine.tex;
}

void FrameRenderer::reload_image() {
    for (Panorama& p : _pano) {
        if (p.tex) {
            GLuint t = p.tex;
            glDeleteTextures(1, &t);
        }
        p = Panorama();
    }
    _image_for.clear();
    _image_error.clear();
}

bool FrameRenderer::image_axes(const std::string& path, PanoramaAxes& out) const {
    for (const Panorama& p : _pano)
        if (p.tex && p.key.size() > path.size() && p.key.compare(0, path.size(), path) == 0 &&
            p.key[path.size()] == '|') {
            out = detected_axes(p.frame);
            return true;
        }
    return false;
}

std::string FrameRenderer::image_error(const std::string& path) const {
    return path == _image_for ? _image_error : std::string();
}

void FrameRenderer::ensure_sky_rays() {
    const CameraState& cam = _spec.cam;
    const Lens& lens = cam.lens;
    const int W = _spec.width, H = _spec.height;
    if (_ray_tex && lens == _ray_lens && W == _ray_w && H == _ray_h &&
        cam.shift[0] == _ray_shift[0] && cam.shift[1] == _ray_shift[1])
        return;
    const int gw = (W + kSkyGridPx - 1) / kSkyGridPx + 1;
    const int gh = (H + kSkyGridPx - 1) / kSkyGridPx + 1;
    float intr[4];
    view_intrinsics(cam, W, H, intr);
    const int proj = std::clamp((int)lens.projection, 0, kNumProjections - 1);
    const int tier = proj >= 3 ? 0 : std::clamp(lens.tier, 0, 2);
    const bool ortho = lens.projection == Projection::Orthographic;
    std::vector<float> g((size_t)gw * gh * 4);
#pragma omp parallel for schedule(dynamic, 4) num_threads(spirula::omp_threads())
    for (int j = 0; j < gh; j++)
        for (int i = 0; i < gw; i++) {
            double r[3] = {0.0, 0.0, 1.0};
            const double px = (double)i * W / (gw - 1), py = (double)j * H / (gh - 1);
            const bool ok = ortho || camhost::generate_ray((px - intr[2]) / intr[0],
                                                           (py - intr[3]) / intr[1], proj,
                                                           tier, lens.dist, r);
            float* o = &g[((size_t)j * gw + i) * 4];
            // CV axes (y down, +z ahead) into GL's.
            o[0] = ok ? (float)r[0] : 0.0f;
            o[1] = ok ? (float)-r[1] : 0.0f;
            o[2] = ok ? (float)-r[2] : 0.0f;
            o[3] = ok ? 1.0f : 0.0f;
        }
    if (!_ray_tex) {
        GLuint t = 0;
        glGenTextures(1, &t);
        _ray_tex = t;
    }
    glBindTexture(GL_TEXTURE_2D, _ray_tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32F, gw, gh, 0, GL_RGBA, GL_FLOAT, g.data());
    glBindTexture(GL_TEXTURE_2D, 0);
    _ray_n[0] = gw;
    _ray_n[1] = gh;
    _ray_w = W;
    _ray_h = H;
    _ray_lens = lens;
    _ray_shift[0] = cam.shift[0];
    _ray_shift[1] = cam.shift[1];
}

void FrameRenderer::ensure_output() {
    const int W = _spec.width, H = _spec.height;
    if (_fbo && W == _out_w && H == _out_h) return;
    if (!_fbo) {
        GLuint f = 0, t = 0;
        glx::GenFramebuffers(1, &f);
        glGenTextures(1, &t);
        _fbo = f;
        _out_tex = t;
    }
    glBindTexture(GL_TEXTURE_2D, _out_tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, W, H, 0, GL_RGBA,
                 GL_UNSIGNED_BYTE, nullptr);
    glBindTexture(GL_TEXTURE_2D, 0);
    glx::BindFramebuffer(GL_FRAMEBUFFER, _fbo);
    glx::FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                              GL_TEXTURE_2D, _out_tex, 0);
    glx::BindFramebuffer(GL_FRAMEBUFFER, 0);
    _out_w = W;
    _out_h = H;
}

void FrameRenderer::composite() {
    const int W = _spec.width, H = _spec.height;
    glx::UseProgram(_prog);
    // The backdrop: the project's panorama, upright in the world, else each
    // model's own sky; with neither, or a colour backdrop, the flat colour.
    // A layer with no model tones the panorama like the other layer's.
    auto transfer_of = [&](int source) {
        if (source < 0 || source >= (int)_slots.size()) return 0;
        const SourceView& v = _slots[(size_t)source]->view;
        return v.kind == SourceView::Splats ? v.transfer : 0;
    };
    unsigned sky[2] = {0u, 0u};
    bool pano[2] = {false, false};
    ckpt::SkyImageFrame frame[2] = {};
    for (int i = 0; _spec.backdrop == (int)Backdrop::Sky && i < 2; i++) {
        const LayerSpec& l = i ? _spec.b : _spec.a;
        const LayerSpec& o = i ? _spec.a : _spec.b;
        if (!_spec.image.empty()) {
            sky[i] = image_of(i, transfer_of(l.source >= 0 ? l.source : o.source), frame[i]);
            pano[i] = sky[i] != 0;
        }
        if (!sky[i]) sky[i] = sky_of(l.source);
    }
    glx::ActiveTexture(GL_TEXTURE0);
    if (sky[0] || sky[1]) ensure_sky_rays();
    for (int i = 0; i < 2; i++) {
        glx::ActiveTexture(GL_TEXTURE0 + i);
        glBindTexture(GL_TEXTURE_2D, _layer_tex[i]);
        glx::ActiveTexture(GL_TEXTURE2 + i);
        glBindTexture(GL_TEXTURE_2D, sky[i]);
        glx::Uniform1i(_u[22 + i], 2 + i);
        glx::Uniform1i(_u[24 + i], sky[i] ? 1 : 0);
        float q[12] = {};
        if (pano[i]) {
            // Against the primary model's axes, as its own sky is.
            const spirula::Sim3 file_to_world =
                _slots.empty() ? spirula::Sim3()
                               : _slots[0]->view.norm_to_world * _slots[0]->view.file_to_norm;
            const PanoramaAxes axes = _spec.image_axes >= 0 && _spec.image_axes < kNumPanoramaAxes
                                          ? (PanoramaAxes)_spec.image_axes
                                          : detected_axes(frame[i]);
            camera_in_panorama(_spec.cam, file_to_world, axes, _spec.up, _spec.image_heading, q);
        } else if (sky[i]) {
            camera_in(_spec.cam, _slots[(size_t)(i ? _spec.b : _spec.a).source]->view.norm_to_world, q);
        }
        for (int r = 0; r < 3; r++)
            glx::Uniform3f(_u[26 + 3 * i + r], q[r * 4], q[r * 4 + 1], q[r * 4 + 2]);
    }
    glx::ActiveTexture(GL_TEXTURE4);
    glBindTexture(GL_TEXTURE_2D, sky[0] || sky[1] ? _ray_tex : 0);
    glx::Uniform1i(_u[32], 4);
    glx::Uniform2f(_u[33], (float)std::max(_ray_n[0], 2), (float)std::max(_ray_n[1], 2));
    glx::Uniform1i(_u[34], pano[0] ? 1 : 0);
    glx::Uniform1i(_u[0], 0);
    glx::Uniform1i(_u[1], 1);
    glx::Uniform1i(_u[2], _layer_tex[0] ? 1 : 0);
    glx::Uniform1i(_u[3], _layer_tex[1] ? 1 : 0);
    glx::Uniform1i(_u[4], _layer_flip[0] ? 1 : 0);
    glx::Uniform1i(_u[5], _layer_flip[1] ? 1 : 0);
    glx::Uniform1i(_u[6], _spec.mode);
    glx::Uniform1i(_u[7], _spec.mask);
    glx::Uniform1f(_u[8], _spec.mix);
    glx::Uniform2f(_u[9], _spec.wipe_dir[0], _spec.wipe_dir[1]);
    glx::Uniform1f(_u[10], (float)W / (float)std::max(H, 1));
    glx::Uniform4f(_u[11], _spec.background[0], _spec.background[1],
                   _spec.background[2], _spec.transparent ? 0.0f : 1.0f);
    glx::Uniform4f(_u[12], _spec.tint[0][0], _spec.tint[0][1], _spec.tint[0][2],
                   _spec.tint[0][3]);
    glx::Uniform4f(_u[13], _spec.tint[1][0], _spec.tint[1][1], _spec.tint[1][2],
                   _spec.tint[1][3]);
    glx::Uniform1f(_u[14], _spec.soft);
    glx::Uniform1f(_u[15], _spec.zoom);
    for (int i = 0; i < 2; i++) {
        const LayerSpec& l = i ? _spec.b : _spec.a;
        glx::Uniform4f(_u[16 + 3 * i], l.opacity, (float)l.mask, l.mask_t, l.mask_soft);
        glx::Uniform4f(_u[17 + 3 * i], l.mask_dir[0], l.mask_dir[1], l.zoom, l.zoom_blur);
        glx::Uniform1i(_u[18 + 3 * i], l.mask_out ? 1 : 0);
    }
    glx::BindVertexArray(_vao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glx::BindVertexArray(0);
    for (int i = 4; i >= 0; i--) {
        glx::ActiveTexture(GL_TEXTURE0 + i);
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    glx::UseProgram(0);
    glx::BindFramebuffer(GL_FRAMEBUFFER, 0);
}

void FrameRenderer::read(std::vector<uint8_t>& out, bool alpha) {
    const int W = _out_w, H = _out_h;
    if (!_fbo || W <= 0 || H <= 0) { out.clear(); return; }
    std::vector<uint8_t> rgba((size_t)W * H * 4);
    glx::BindFramebuffer(GL_FRAMEBUFFER, _fbo);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
    glx::BindFramebuffer(GL_FRAMEBUFFER, 0);
    const int C = alpha ? 4 : 3;
    out.resize((size_t)W * H * C);
#pragma omp parallel for schedule(static) num_threads(spirula::omp_threads())
    for (int y = 0; y < H; y++) {
        const uint8_t* src = &rgba[(size_t)(H - 1 - y) * W * 4];
        uint8_t* dst = &out[(size_t)y * W * C];
        for (int x = 0; x < W; x++) {
            const uint8_t* p = src + x * 4;
            uint8_t* q = dst + x * C;
            if (alpha) {
                const int a = p[3];
                for (int c = 0; c < 3; c++)
                    q[c] = a ? (uint8_t)std::min(255, (p[c] * 255 + a / 2) / a) : 0;
                q[3] = (uint8_t)a;
            } else {
                q[0] = p[0];
                q[1] = p[1];
                q[2] = p[2];
            }
        }
    }
}

}  // namespace gui::render
