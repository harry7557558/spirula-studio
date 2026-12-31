#pragma once

// One frame of a RenderProject, for the preview and for the file: each model
// drawn by its own renderer (the engine for splats, GL for points and
// meshes) and the layers composited on the GPU with the shot's transition,
// the fades and the background. docs/notes/render-video.md.
//
// GUI thread only -- the GL work happens in poll(); the splat renders run on
// RenderWorker threads under the engine lock the viewer panes share.

#include "app/gui/PreviewRenderer.h"
#include "app/gui/render/Panorama.h"
#include "app/gui/render/ThinLens.h"
#include "app/gui/render/TransitionFx.h"
#include "app/gui/render/Trajectory.h"
#include "app/webviewer/RenderWorker.h"
#include "checkpoint/BackgroundExport.h"
#include "core/Similarity.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <string>
#include <thread>
#include <vector>

namespace gui::render {

// A model as the render sees it, filled in by the owner of the panes.
struct SourceView {
    enum Kind { Splats = 0, Points, Mesh };
    Kind kind = Splats;
    std::string key;                    // what is loaded; a change rebuilds
    // The model's normalized frame (what its renderer is given) into the
    // project's world, and its file's coordinates into that frame.
    spirula::Sim3 norm_to_world;
    spirula::Sim3 file_to_norm;
    // Splats: how the viewer renders them (`cfg.primitive` is what they were
    // trained as), and the file an effect reads back.
    ViewerRenderConfig cfg;
    ViewerHooks hooks;
    std::string file;
    int sh_max = 0;
    // Splats: the colour space the viewer shows them in, which their sky follows.
    std::string gamut;
    int transfer = 0;
    bool linear = false;
    // Splats being edited: which survive, or empty when all do.
    std::shared_ptr<const std::vector<uint8_t>> alive;
    // Points and meshes, valid while the owner's viewer holds them.
    const ParsedDataset* ds = nullptr;
    const PostSplitCameras* post = nullptr;
    const meshing::MeshData* mesh = nullptr;
    float mesh_t2n[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
};

// A 3D transition acting on one layer's points, splats or vertices
// (TransitionFx.h): the frame it moves in, world frame, and the quantiles
// along it, world units from the centre.
struct LayerFx {
    int kind = 0;                       // a Transition from Dust on; 0 none
    bool incoming = false;
    float t = 0.0f;
    float p[2] = {0.0f, 0.0f};
    double centre[3] = {0, 0, 0}, up[3] = {0, 0, 1}, e1[3] = {1, 0, 0}, e2[3] = {0, 1, 0};
    double radius = 1.0;
    FxGeo q;                            // only its tables are read
};

// One model in one frame, and what an effect is doing to it. A model whose
// look changes between keyframes is drawn both ways and mixed on screen:
// `style[1]` by `style_mix`, when `variants` is 2.
struct LayerSpec {
    int source = -1;                    // -1: nothing
    SourceStyle style[2];
    int variants = 1;
    float style_mix = 0.0f;
    float grow = 1.0f;                  // splat and point size, 1 = as made
    float fade_in = 1.0f;               // splat opacity while growing in
    // Keep only one side of the level `clip_n`.P = `level`, world frame,
    // with `glow` before the cut lit up.
    int clip = 0;                       // 0 none, 1 keep below, 2 keep above
    double clip_n[3] = {0, 0, 1};
    double level = 0.0;
    float glow = 0.0f;
    float glow_col[3] = {1.0f, 0.86f, 0.6f};
    LayerFx fx;
    // Its picture on its own (mode 3): faded, masked by a wipe or an iris
    // -- or by what the mask has not reached yet, `mask_out` -- and zoomed.
    float opacity = 1.0f;
    int mask = 0;                       // 0 none, 1 wipe, 2 iris
    bool mask_out = false;
    float mask_t = 0.0f, mask_soft = 0.01f;
    float mask_dir[2] = {1, 0};         // image space, y down
    float zoom = 1.0f, zoom_blur = 0.0f;
};

// Where a model is, robust to what floats far from it: the per-axis median
// of its elements, unweighted, and the 90th-percentile distance from it of
// those within four median distances; world frame.
struct SceneCore {
    double centre[3] = {0, 0, 0};
    double radius = 1.0;
};

// Visible bounds for transition quantiles: half-angle tangents, orthographic
// half-extents in world units, or a wide lens's cone angle.
struct FxView {
    double pos[3] = {0, 0, 0}, fwd[3] = {0, 0, -1}, right[3] = {1, 0, 0}, up[3] = {0, 1, 0};
    double tx = 1.0, ty = 1.0;
    double cone = 0.0;                  // radians; > 0 replaces tx and ty
    bool orthographic = false;
};

struct FrameSpec {
    CameraState cam;
    // Cameras whose pictures average into the frame, in linear light, in
    // place of `cam`'s own: a lens's aperture (lens_views).
    std::vector<CameraState> views;
    // The focus check, when both are > 0: splats tinted where they are off the
    // `focus` by more than `sharp` dioptres, green before it and blue behind.
    double focus = 0.0, sharp = 0.0;
    int width = 0, height = 0;
    double up[3] = {0, 0, 1};
    LayerSpec a, b;                     // a under b
    // 0: mix(a, b) by `mix` through `mask` (0 all, 1 wipe, 2 iris); 1: b
    // over a, each moved in 3D, over their skies mixed by `mix`; 2: a zooms
    // past as b arrives, by `zoom`; 3: b over a, each as its own LayerSpec says.
    int mode = 0;
    int mask = 0;
    float mix = 1.0f;
    float wipe_dir[2] = {1, 0};         // image space, y down
    float soft = 0.01f;                 // of a wipe's or an iris's edge
    float zoom = 0.0f;
    // Two tints over everything: a dip, then a fade; rgb + amount.
    float tint[2][4] = {};
    float background[3] = {0, 0, 0};
    int backdrop = 0;                   // Backdrop (RenderProject.h)
    std::string image;                  // Sky: a panorama in place of the skies
    float image_heading = 0.0f;         // degrees about up
    int image_axes = -1;                // PanoramaAxes; -1: what the file names
    bool transparent = false;
};

class FrameRenderer {
public:
    FrameRenderer();
    ~FrameRenderer();

    // The models on offer. Unchanged keys keep their renderers.
    void set_sources(const std::vector<SourceView>& sources);
    int source_count() const { return (int)_slots.size(); }

    // Start a frame; one still in flight is abandoned.
    void request(const FrameSpec& f);
    // Forget the frame in flight, for a cancelled export.
    void abandon() { _stage = Stage::Idle; _passes.clear(); }
    // Enough views of the requested frame are in to be shown; the rest refine
    // the picture where it is.
    bool shown() const { return _shown; }
    // Collect the splat renders, draw the rest and composite. True once the
    // requested frame is finished; `wait` seconds may be spent blocking on
    // the engine, which an export wants and the preview does not.
    bool poll(double wait = 0.0);
    bool busy() const { return _stage == Stage::Rendering; }
    uint64_t frames_done() const { return _done; }

    // The last finished frame: a GL texture (rows bottom-up) and its pixels,
    // rows top-down, straight alpha when `alpha`, RGB otherwise.
    unsigned texture() const { return _out_tex; }
    int width() const { return _out_w; }
    int height() const { return _out_h; }
    void read(std::vector<uint8_t>& out, bool alpha);

    // How far along `r` the first surface is, by a small picture of its own; a
    // new one replaces the one asked before. A splat one holds up no frame.
    void request_depth(const FocusRay& r);
    bool depth_pending() const { return _probe.asked; }
    // True once it is known: `out` in world units, 0 with nothing there.
    bool poll_depth(double wait, double& out);

    // Effects that rewrite splats need them host-side: read on demand, in
    // the background. True once `source` has them (or needs none).
    bool effects_ready(int source);
    // SceneCore of `source`; false until its elements are read. Then the
    // quantiles of its elements along a frame through `centre`, into `q`:
    // of those `view` sees, when given and it sees enough of them.
    bool scene_core(int source, SceneCore& out);
    bool scene_quantiles(int source, const double centre[3], const double up[3],
                         const double e1[3], const double e2[3], FxGeo& q,
                         const struct FxView* view = nullptr);

    std::string take_error();
    // Why `path` could not be the panorama, once a frame has tried it; the
    // frame shows what is behind it instead.
    std::string image_error(const std::string& path) const;
    // The axes `path` names for itself, once a frame has read it.
    bool image_axes(const std::string& path, PanoramaAxes& out) const;
    // Read the panorama again: the same path may hold a new file.
    void reload_image();
    void destroy_gl();

private:
    struct SplatHost;
    struct Slot;
    enum class Stage { Idle, Rendering };

    // One render of one model: a layer, drawn in one of its looks. A splat
    // model's worker keeps a single request slot, so its passes go one at a
    // time -- two at once and the first would never come back.
    struct Pass {
        int layer = 0, variant = 0;
        uint64_t id = 0;                // worker request, 0 = not sent yet
        double sent = 0.0;
        bool ready = false;
        bool flip = false;              // rows top-down (a worker's) or GL's
        unsigned tex = 0;
    };
    // One view of the frame: its passes sent, collected, and made into layers.
    void start_view();
    bool collect(double wait);
    void draw_layers(std::vector<Pass>& passes);
    void submit(Pass& p);
    bool ensure_gl(Slot& s);
    unsigned draw_gl_layer(Slot& s, const LayerSpec& l, const SourceStyle& style);
    bool ensure_compositor();
    // `dst` becomes mix(a, b, w), rows GL's way up; `b` may be 0.
    void blend(unsigned a, bool flip_a, unsigned b, bool flip_b, float w, unsigned dst);
    // The textures a frame is made in: a pass each, a layer each, one view's
    // picture, and the sum of the views in linear light.
    enum { kPassTex = 0, kLayerTex = 4, kViewTex = 6, kSumTex, kPoolSize };
    unsigned target(int index);
    // Draw into `tex`, the frame's size, from here on.
    void bind_target(unsigned tex);
    void ensure_output();
    // The view just composited into the sum, and the mean of `done` out of it.
    void add_view(int done, bool show);
    unsigned sky_of(int source);
    // The panorama as `layer` draws it, through its model's tone curve.
    unsigned image_of(int layer, int transfer, ckpt::SkyImageFrame& frame);
    void ensure_sky_rays();
    // The layers over their backdrop, into the target bound.
    void composite();

    std::vector<std::unique_ptr<Slot>> _slots;
    std::vector<std::unique_ptr<PreviewRenderer>> _idle_previews;
    FrameSpec _spec;
    Stage _stage = Stage::Idle;
    std::vector<Pass> _passes;
    int _view = 0;                      // of _spec.views, in flight
    bool _shown = false;
    struct Probe {
        bool asked = false;
        uint64_t id = 0;                // a worker's, 0 when `depth` is known
        FocusRay ray;
        double depth = 0.0;
    } _probe;
    unsigned _layer_tex[2] = {0, 0};
    bool _layer_flip[2] = {false, false};
    uint64_t _done = 0;
    std::string _error;

    unsigned _prog = 0, _vao = 0, _fbo = 0, _out_tex = 0;
    // Per layer: the panorama texture and the path and tone curve it holds.
    struct Panorama {
        std::string key;
        unsigned tex = 0;
        ckpt::SkyImageFrame frame = ckpt::SkyImageFrame::Other;
    } _pano[2];
    std::string _image_for, _image_error;
    int _out_w = 0, _out_h = 0;
    int _u[35] = {};
    // Camera-space rays over the frame, for the skies; remade when the lens is.
    unsigned _ray_tex = 0;
    int _ray_n[2] = {0, 0};
    int _ray_w = 0, _ray_h = 0;
    Lens _ray_lens;
    double _ray_shift[2] = {0, 0};
    // The blend pass, the mean of the views, and what both draw into.
    unsigned _blend_prog = 0, _mean_prog = 0, _blend_fbo = 0;
    int _bu[6] = {}, _mu[2] = {};
    unsigned _tex_pool[kPoolSize] = {};
    int _pool_w = 0, _pool_h = 0;
};

}  // namespace gui::render
