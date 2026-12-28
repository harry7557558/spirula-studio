#pragma once

// Mask prompts and static frame stencils on the pixels preparation writes.
// Clicks belong to an object and a frame; drawn areas can belong to a camera.

#include "app/FrameMask.h"
#include "app/gui/GlLoader.h"
#include "app/gui/MaskSettings.h"
#include "app/gui/ModelCache.h"
#include "app/gui/PreviewFrames.h"
#include "app/gui/StencilEdit.h"
#include "app/gui/StencilPreset.h"
#include "app/gui/StencilSetMenu.h"
#include "app/gui/edit/EditTool.h"
#include "app/gui/mask/Livewire.h"
#include "app/gui/mask/MaskWindow.h"
#include "app/gui/mask/PathTool.h"
#include "app/gui/mask/PenTool.h"

#include <atomic>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

namespace gui {

class SegmentPanel {
public:
    // Both out of line: the pimpl'd Job is incomplete here.
    SegmentPanel();
    ~SegmentPanel();

    // `src` carries the decoder and the FrameLook the run will use, so the
    // picture here is the file it writes. Video listing and probing run on the
    // panel worker; frame decoding follows there after the list is ready.
    void open(const PreviewSource& src, const MaskModelFiles& model,
              std::optional<PreviewFrame> initial = std::nullopt);
    bool is_open() const { return _open; }
    void close();
    // The source preview's frame: a video's frame number, or a photo's path. A
    // frame outside the clip lands on its nearer end; one counted on another
    // camera's clock (PreviewFrame::camera) brings that camera.
    void show_frame(const PreviewFrame& frame);
    // A table row's camera, selected and given its own areas after listing.
    void edit_camera(std::string camera) { _camera_request = std::move(camera); }

    // Draws the modal window. Call once per frame from the dataset screen,
    // inside its ImGui frame. Both arguments are edited in place.
    void draw(MaskSettings& settings, app::FrameStencil& stencil);

    // Frees the GL textures; call while the GL context is current.
    void destroy_gl();

    // Whether the drawn shapes changed since the last call.
    bool take_shapes_edited() { return std::exchange(_shapes_edited, false); }
    // The output folder, whose kDatasetStencilDir the Load menu offers.
    void set_workspace(const std::string& w) { _workspace = w; }
    // A border the run knows rather than fits (a panorama's lens switched off),
    // shown and masked in place of any fitted one.
    void set_known_border(std::optional<app::MaskShape> b) { _known_border = std::move(b); }
    // Load menu's "Other file...": the caller owns the file picker.
    bool take_browse_request() { return std::exchange(_browse_requested, false); }
    // Shown where a click or prompt finds no model: draws a picker and returns
    // the model once the user takes one, empty until then.
    void set_model_picker(std::function<MaskModelFiles()> pick) {
        _pick_model = std::move(pick);
    }
    // `whole`: a per-camera set as saved, clearing what it does not name.
    bool load_file(app::FrameStencil& stencil, const std::string& path, bool whole = false);
    // A saved set to change here, on `camera` where there are several. Call
    // after open(); draw() loads it once the frames are listed, because where
    // it goes depends on the cameras.
    struct EditRequest {
        StencilPreset set;
        std::string camera;
    };
    void edit_saved(EditRequest request) {
        edit_camera(request.camera);
        _edit_request = std::move(request);
    }

private:
    struct Rgb;
    struct Job;
    // Select picks shapes; Points drops the model's clicks.
    enum class DrawTool { Select, Points, Shape, Eraser, Path, Pen };
    // One undo step. Clicks only where the step changed them: a stencil
    // converts on its own, and undoing it leaves the clicks as they are.
    struct CanvasStep {
        CanvasStep(app::FrameStencil s, std::optional<std::vector<MaskClick>> c = std::nullopt)
            : stencil(std::move(s)), clicks(std::move(c)) {}
        app::FrameStencil stencil;
        std::optional<std::vector<MaskClick>> clicks;   // every input's: settings.clicks
    };

    void start_job(const MaskSettings& s, const app::FrameMask& stencil);
    void start_detect();
    void start_livewire();
    // The key the worker's Job uses for the shown frame, so the panel can
    // tell whether the edge map it holds is this frame's.
    std::string shown_frame_key() const;
    // Where show_frame()'s frame sits in _frames; -1 for a photo not in it.
    int frame_position(const PreviewFrame& frame) const;
    // The camera shown becomes _folders[k], at the same place in the capture.
    void select_folder(int k);
    void upload_preview();
    // `win` is the part of the frame on screen, normalized (u0, v0, u1, v1).
    void upload_stencil(const app::FrameMask& stencil, const float win[4], int w, int h);
    void draw_image(MaskSettings& settings, app::FrameStencil& stencil,
                    bool& edited);
    void draw_objects(MaskSettings& settings, const app::FrameStencil& stencil, bool& edited);
    void draw_stencil(app::FrameStencil& stencil, bool& edited);
    void draw_tools(MaskSettings& settings, app::FrameStencil& stencil, bool& edited);
    void draw_saved_areas(app::FrameStencil& stencil);
    void start_editing(app::FrameStencil& stencil, const StencilPreset& set);
    bool show_camera(const std::string& camera);
    // A pen shape's anchors and handles under Select, or the pen with Ctrl:
    // hover, grab, drag, and the history step on release. True: the pointer
    // is on one of them, so the click is not the canvas's.
    bool edit_points(app::FrameStencil& stencil, app::MaskShape& shape, float mu, float mv,
                     float cw, float ch, bool hovered, bool& edited);
    // A lone pick's handles; with `select`, picking, moving and box-selecting
    // shapes and clicks too. (mu, mv) is the pointer, normalized, on a canvas
    // of cw x ch pixels. True while the pointer is theirs.
    bool select_on_canvas(MaskSettings& settings, app::FrameStencil& stencil, float mu, float mv,
                          float cw, float ch, bool pointer, bool select, bool& edited);
    // Points: grab and drag the model's clicks on this frame. True while the
    // pointer is on one or moving them.
    bool drag_clicks(MaskSettings& settings, const app::FrameStencil& stencil, float mu,
                     float mv, float cw, float ch, bool pointer, bool& edited);
    // The shown click under the pointer, as a settings.clicks index, or -1.
    int click_at(const MaskSettings& settings, float mu, float mv, float cw, float ch) const;
    // Moves the picked clicks by a normalized step, kept on the picture.
    void move_clicks(MaskSettings& settings, float du, float dv);
    // Delete (when `erase`), Ctrl+A, Ctrl+I and Ctrl+D on what the tool
    // picks: clicks under Points, shapes under the drawing tools, both under Select.
    void selection_keys(MaskSettings& settings, app::FrameStencil& stencil, bool erase,
                        bool& edited);
    // The model's clicks on the shown frame and camera, as settings.clicks indices.
    std::vector<int> clicks_here(const MaskSettings& settings) const;
    // Points needs a model that takes clicks.
    bool clicks_ok() const;
    DrawTool default_tool() const;
    // The pen over the selected pen shape: add, delete or convert an anchor.
    bool pen_on_shape(app::FrameStencil& stencil, app::MaskShape& shape, float mu, float mv,
                      float cw, float ch, bool hovered, bool& edited);
    // Every change to the stencil goes through here, for undo.
    void change_shapes(app::FrameStencil& stencil, bool& edited);
    // Before a step that changes the model's clicks, with or without shapes.
    void change_clicks(const app::FrameStencil& stencil, const MaskSettings& settings,
                       bool& edited);
    void undo_step(MaskSettings& settings, app::FrameStencil& stencil, bool redo, bool& edited);
    // A plain stroke removes; Subtract, the eraser and Ctrl each flip it.
    bool stroke_removes(bool ctrl) const;

    // What the tools edit: the input's stencil, or with separate areas on,
    // the shown camera's (a copy of the input's until it is drawn on).
    app::CameraStencil& scope(app::FrameStencil& stencil);
    void set_per_camera(app::FrameStencil& stencil, bool on);
    // The camera folders this input writes, keyed as shown_camera() keys them;
    // worked out when the listing lands, into _cameras.
    std::vector<std::string> camera_names() const;

    // The stencil as it will be written: the shapes plus, when asked for, the
    // border this panel found, shrunk by the current amount.
    app::FrameMask resolved(const app::FrameStencil& stencil) const;

    // The settings hold every input's clicks; these are the ones on this picture.
    bool mine(const MaskClick& c) const { return c.source == _src.clicks_from(); }

    // A photo input's file's subfolder under the input. "" for a video.
    std::string camera_of(const std::string& file) const;
    // Where the run puts that file's frames (DatasetPrep's StencilRaster
    // keys): its subfolder, under the shown lens's cam<k>/ for packed photos.
    std::string file_camera(const std::string& file) const;

    // The folder the shown frame lands in under the input's images: a 360
    // view, one lens of a multi-lens file, or the photo's own subfolder.
    std::string shown_camera() const;

    bool _open = false;
    MaskModelFiles _model;
    PreviewSource _src;
    // What the run splits this input into; one empty name for one camera.
    std::vector<std::string> _folders;
    std::vector<std::string> _cameras;
    int  _folder_idx = 0;
    std::vector<PreviewFrame> _frames;
    // Every image of a photo input; the border fit reads the ones sharing the
    // shown frame's camera folder. The slider offers all of them, a fit two dozen.
    std::vector<std::string> _all_files;
    bool _frames_ready = false;         // guarded by _mu
    PreviewSource _listed_src;          // guarded by _mu
    std::vector<PreviewFrame> _frames_pending;
    std::vector<std::string> _all_files_pending;
    std::vector<std::string> _folders_pending;
    int  _frame_idx = 0;
    std::optional<PreviewFrame> _target_frame;   // until the listing lands
    std::optional<std::string> _camera_request;
    bool _frame_dirty = true;           // the chosen frame changed
    bool _needs_run = false;            // prompt edited; rerun on release
    std::atomic<bool> _listing{false};

    // ---- the stencil ----

    // The border of the camera the shown frame belongs to -- the run fits one
    // per camera and so does this -- carrying no shrink, so the slider
    // re-applies it without another fit.
    app::BorderDetect _border;          // UI thread
    std::optional<app::MaskShape> _known_border;
    std::string _border_camera;         // which camera _border was fitted on
    app::BorderDetect _border_pending;  // guarded by _mu
    bool _border_ready = false;         // guarded by _mu
    std::atomic<bool> _detecting{false};
    bool _detect_asked = false;         // a fit has been asked for at least once
    // Picked shapes of scope(); a lone one carries handles. _sel_camera is
    // the camera scope() edited when they were picked: another clears them.
    ListSelection _shape_sel;
    std::string _sel_camera;
    // Which of its handles is being dragged, kDragBody for every picked shape,
    // -1 for none. The body drag is relative, so it also remembers where the
    // pointer was last frame.
    static constexpr int kDragBody = -2;
    int   _drag_handle = -1;
    float _drag_from_u = 0.0f, _drag_from_v = 0.0f;
    int   _drag_pick = -1;              // a press on a picked shape: picked alone if it never moves
    // Select's box drag, normalized: where it started, and what was picked
    // before it (Shift adds to that, Ctrl toggles).
    bool  _marquee = false;
    float _marquee_from[2] = {0.0f, 0.0f};
    ListSelection _marquee_base, _marquee_click_base;
    bool  _marquee_toggle = false;
    // The model's clicks on this frame under Select and Points, as
    // settings.clicks indices. A kDragBody drag moves them with the shapes.
    ListSelection _click_sel;
    bool  _click_drag = false;          // Points' drag
    bool  _click_moved = false;
    float _click_from[2] = {0.0f, 0.0f};    // pointer last frame, normalized
    int   _click_pick = -1;             // as _drag_pick
    // A pen shape's point being dragged (Select, or the pen with Ctrl or
    // Alt), relative like the body: where it and the pointer were at the grab.
    PenPart _pt_part = PenPart::None;
    int   _pt_anchor = -1;              // also the picked anchor Delete removes
    float _pt_from[2] = {0.0f, 0.0f};
    float _pt_press[2] = {0.0f, 0.0f};
    bool  _pt_moved = false;
    bool  _pt_pull = false;             // Alt on an anchor under the pen: new handles
    GLuint _stencil_tex = 0;
    std::string _stencil_key;           // what _stencil_tex was built from
    float _stencil_win[4] = {0.0f, 0.0f, 1.0f, 1.0f};   // and the part of the frame it covers

    // The canvas: the mask editor's view over the preview's pixels, reset
    // when their size changes.
    mask::View _view;
    int _view_w = 0, _view_h = 0;
    bool _panning = false;

    // ---- the drawing tools ----
    DrawTool _draw = DrawTool::Points;
    EditTool _tool;                     // Box to Brush, for Shape and Eraser
    bool _subtract = false;
    float _brush_pct = 2.0f;            // radius, % of the picture's shorter side
    SnapshotHistory<CanvasStep> _history;
    app::FrameStencil _drag_before;     // the stencil as a drag found it
    // And the clicks, when it may move them; empty after a click placed by the
    // same press, whose step is already taken.
    std::optional<std::vector<MaskClick>> _drag_clicks;
    std::string _drag_before_key;       // and its edited shapes, spelled
    bool _shapes_edited = false;
    std::vector<StencilPreset> _saved;  // refreshed when the load popup opens
    std::vector<StencilPreset> _in_dataset;
    StencilSetMenu _set_menu;
    std::optional<EditRequest> _edit_request;
    std::optional<StencilPreset> _editing;  // what Save changes writes over
    std::string _workspace;
    bool _browse_requested = false;
    std::function<MaskModelFiles()> _pick_model;
    bool _model_missing = false;        // under _mu: a prompt wants one
    std::string _save_name;
    std::string _saved_msg;
    bool _saved_msg_err = false;
    mask::PathTool _path;
    mask::PenTool _pen;
    std::unique_ptr<mask::Livewire> _livewire;          // UI thread
    std::string _livewire_key;                          // frame it was built for
    std::unique_ptr<mask::Livewire> _livewire_pending;  // guarded by _mu
    std::string _livewire_pending_key;                  // guarded by _mu
    bool _livewire_ready = false;                       // guarded by _mu
    double _livewire_ms = 0.0;                          // guarded by _mu
    std::atomic<bool> _livewiring{false};

    // The composited RGB preview handed to GL, guarded by _mu.
    std::mutex _mu;
    std::vector<uint8_t> _preview;
    int _preview_w = 0, _preview_h = 0;
    bool _preview_dirty = false;
    std::string _status, _error;
    std::string _notice;            // what the model did not find; guarded by _mu
    float _kept_fraction = -1.0f; // guarded by _mu
    // What is left for feature points; -1 without a feature prompt. Ditto.
    float _feature_fraction = -1.0f;

    GLuint _tex = 0;
    int _tex_w = 0, _tex_h = 0;

    std::thread _worker;
    std::atomic<bool> _busy{false};
    std::atomic<bool> _cancel{false};
    std::unique_ptr<Job> _job;          // the session, kept warm between runs
};

}  // namespace gui
