#pragma once

// CompareView -- up to four finished models under one camera, laid out in one
// pane, two, three or a 2x2 grid: the viewer screen, a finished mesh beside its
// splats included. Design: docs/notes/compare-view.md.
//
// It owns the engine while it is open (engine_reset at both ends), so opening
// it is a session-destroying action for GuiApp and nothing else may render
// from the engine meanwhile. GUI thread only.

#include "app/gui/SplatViewer.h"
#include "app/gui/ViewportPanel.h"
#include "app/gui/edit/EditSession.h"
#include "app/gui/edit/MeshDoc.h"
#include "app/gui/render/RenderSession.h"
#include "core/Similarity.h"
#include "data/CloudRegistration.h"
#include "i18n/Message.h"

#include <atomic>
#include <thread>

#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace gui {

class CompareView {
public:
    // Four is where a pane stops being big enough to judge a render in.
    static constexpr int kMaxModels = 4;

    ~CompareView();

    // Take the engine over and show `path` alone.
    void open(const std::string& path);
    // Beside what is already open; ignored when full. `title` names the pane
    // when the model has a role rather than just a filename (the meshing
    // screen's two sides); otherwise the file's own name is used.
    void add(const std::string& path, const spirula::i18n::Msg* title = nullptr);
    // Hand the engine back. Safe when nothing is open.
    void close();

    // Whether the engine is this object's: true from the first add() until
    // close(), which is what the owner keys the viewport handover on -- the
    // last model being closed does not hand the engine back.
    bool holds_engine() const { return _engine_taken; }
    int count() const { return (int)_models.size(); }
    // Which pane holds `path`, or -1. What a screen that offers a list of
    // models to show needs, since the panes are the list.
    int index_of(const std::string& path) const;
    // What each pane was opened from, in pane order.
    std::vector<std::string> paths() const;
    // The pane the screen is about: the edited or rendered one, else the
    // first; -1 when none is open.
    int primary_pane() const;
    // Pane `index`'s model: the path asked for, the file read, and the dataset
    // folder when it is a dataset's reconstruction. Not ready when out of range.
    struct PaneSource {
        std::string asked, file, dataset;
        bool ready = false, splats = false;
    };
    PaneSource pane_source(int index);
    // Reads the view volume of the panes showing `file` again.
    void reload_volume(const std::string& file);
    // Show or hide one, leaving the others alone. The removal is deferred to
    // the next poll(), like every other one.
    void set_shown(const std::string& path, bool on,
                   const spirula::i18n::Msg* title = nullptr);
    bool full() const { return count() >= kMaxModels; }
    // Recent paths offered by the "add" menu, refreshed by the owner each
    // frame -- this object has no settings of its own.
    void set_recents(const std::vector<std::string>& r) { _recents = r; }
    // Called when the user asks for a file picker (the owner owns the dialog).
    void set_pick_file(std::function<void()> f) { _pick_file = std::move(f); }
    // The other files written beside `path` by whatever produced it, so an
    // edit can reach them too. The owner knows; this does not.
    void set_siblings_of(
        std::function<std::vector<std::string>(const std::string&)> f) {
        _siblings_of = std::move(f);
    }
    // Told the file an edit was just saved to.
    void set_on_model_saved(std::function<void(const std::string&)> f) { _on_model_saved = std::move(f); }
    // Asked to export a splat pane's model, by its path.
    void set_on_export(std::function<void(const std::string&)> f) { _on_export = std::move(f); }

    // ---- editing (docs/notes/gui-editing-plan.md) ----
    // Open the pane's model for editing, or give it back. One pane at a time:
    // the tools own that viewport's left button while they are there.
    void begin_edit(int index);
    // ... as soon as the first model's loader finishes, which is how a screen
    // hands a model it has only just asked for straight to the editor.
    void edit_first_when_ready() { _edit_when_ready = true; }
    // `reload` false when the panes are going away with the edit.
    void end_edit(bool reload = true);
    int editing() const { return _edit_index; }
    bool edit_busy() const { return _edit_loading.load(); }
    EditSession& edit() { return _edit; }
    const EditSession& edit() const { return _edit; }
    // True while an edit has changes that have not been written out.
    bool edit_dirty() const;
    // Ask before those changes are thrown away; `then` runs on a yes. With
    // nothing unsaved it runs straight away.
    void confirm_discard_edits(std::function<void()> then);

    // ---- rendering a photo or a video (docs/notes/render-video.md) ----
    // Render with this pane's model as the primary one; every other open
    // model is on offer as a source. The editor, when it is open on the same
    // pane, stays open behind it -- what it did shows in the render.
    void begin_render(int index);
    void render_first_when_ready() { _render_when_ready = true; }
    // The same, then with this camera project open in the render.
    void render_project_when_ready(const std::string& path) {
        _render_when_ready = true;
        _render_project = path;
    }
    void end_render(bool switching = false);
    int rendering() const { return _render_index; }
    render::RenderSession& render() { return _render; }
    const render::RenderSession& render() const { return _render; }
    // Which panel is beside the panes: the editor's, the render's, or none.
    enum class Sidebar { None, Edit, Render };
    Sidebar sidebar() const;
    // Playing back, exporting or refining a pane: the window keeps drawing.
    bool animating() const {
        if (_render.animating() || _align_busy.load()) return true;
        if (_inspection && (_inspection->src.state() == SplatViewer::State::Loading ||
                            _inspection->panel.refining())) return true;
        for (const auto& m : _models)
            if (m->panel.refining()) return true;
        return false;
    }
    bool render_work_active() const {
        if (_render.animating()) return true;
        if (_inspection && _inspection->panel.render_work_active()) return true;
        for (const auto& m : _models)
            if (m->panel.render_work_active()) return true;
        return false;
    }

    // Attach panels whose loaders have finished and refresh the placements.
    // Once a frame, before draw().
    void poll();
    // The add button and, with two or more open, the link and the wipe; on
    // the caller's row.
    void draw_toolbar();
    // Panes showing splats through the engine, for screenshots
    // (defined in Screenshot.cpp).
    struct PaneShot {
        ViewportPanel* panel;
        std::string asked, file;
        int64_t splats;
    };
    std::vector<PaneShot> splat_panes();
    // The panes themselves, `height` tall (0 = all that is left).
    void draw(float height);
    void destroy_gl();
    std::vector<std::string> drain_log();

private:
    struct Model {
        // What was asked for, which is how a caller names a pane again. The
        // viewer's own path() is cleared when it closes.
        std::string path;
        SplatViewer src;
        ViewportPanel panel;
        const spirula::i18n::Msg* title = nullptr;
        int slot = -1;              // engine scene slot
        uint64_t load_id = 0;       // a new one each time the file is read
        uint64_t uid = 0;           // the pane's own, for as long as it is open
        // Its run's training frame into the file it read (_saved_moves).
        spirula::Sim3 moved;
        bool attached = false;
        bool up_known = false;      // its run's up handed to the panel, or none to hand
        int after_compute_load = 0;
        int nav_edits_seen = 0;      // ViewportPanel::nav_edits() at the last link
        std::string action_error;
        // Placement in the shared frame. `align` puts the model in the FIRST
        // model's frame rather than in its own; the rest is the hand
        // adjustment on top of that.
        bool align = true;
        // Its file's coordinates into the first model's: identity until
        // auto-align finds that the two files do not share them.
        spirula::Sim3 file_to_first;
        bool align_scale = true;
        bool align_failed = false;
        std::string align_status;
        float offset[3] = {0, 0, 0};
        float euler[3] = {0, 0, 0};   // degrees, applied X then Y then Z
        float scale = 1.0f;
    };

    void take_engine();
    // Read a pane's model from disk again, in place: what a save over the
    // file it was loaded from leaves it needing.
    void reload(int index);
    void remove(int index);
    void move(int index, int dir);
    int  claim_slot();
    // Pane `index` is about to be the first: the others follow it.
    void rebase_alignment(int index);
    void attach(Model& m);
    // Recompute every pane's model->shared similarity from the placements.
    void update_placements();
    // engine_blit_view refuses to run before engine_viewer_init, and the grid
    // it draws belongs to whichever model defines the shared frame.
    void ensure_viewer_overlay();
    // `beside` draws to the right of the pane's image, inside the pane.
    void draw_pane(int index, const ImVec2& size, const std::function<void()>& beside = {});
    void draw_placement_popup(int index);
    // The panel driving the link this frame: the one being dragged (sticky
    // for the length of a drag), else whichever moved.
    ViewportPanel* link_master();

    // One mutex for every panel's render worker: the engine binds one scene
    // at a time, so two panels rendering at once would race over which.
    // Declared before the models, which hold a pointer to it.
    std::mutex _engine_mutex;
    std::vector<std::unique_ptr<Model>> _models;
    bool _engine_taken = false;
    bool _link = true;
    bool _wipe = false;
    int _wipe_count = 0;
    std::vector<float> _wipe_splits;
    // Whose frame the axes/grid overlay was built for; "" when there is none.
    std::string _overlay_key;
    uint32_t _slots_used = 0;
    uint64_t _loads = 0;
    // Pane-menu actions, applied by the next poll(): a pane cannot remove or
    // reorder itself while its own popup is being drawn inside it.
    int _pending_remove = -1;
    // Asked for by the render, by pane uid: one a frame, since each can move
    // the render to another pane.
    std::vector<uint64_t> _pending_remove_uids;
    int _pending_view = -1;
    bool _pending_view_edit = false;
    uint64_t _uids = 0;
    // The editor's placement copied onto the other panes (EditSession's
    // "move the others with it"), so that they go back when it ends.
    bool _synced = false;
    void sync_placements();
    spirula::Sim3 file_to_norm_of(Model& m);
    static spirula::Sim3 file_to_first_of(const Model& m) {
        return m.align ? m.file_to_first : spirula::Sim3();
    }
    int _pending_move = 0;
    int _pending_move_index = -1;

    // Reading a model a second time is what editing costs: the viewer keeps
    // nothing host-side, and a hundred-megabyte PLY must not block a frame.
    void finish_edit_load();
    bool can_auto_align(int index) const;
    void start_auto_align(const std::vector<int>& indices);
    void finish_auto_align();
    void cancel_auto_align();
    // Apply one mesh edit's deletions to every OTHER mesh pane.
    void show_sibling_meshes(int except, const FaceCut& cut);

    // The models as the render sees them, rebuilt once a frame.
    void feed_render();
    // The dataset a run's model was made from, read in the background and
    // moved into the model's own frame: its cameras and lenses are what the
    // render offers to start from. nullptr until it is ready, or when none.
    const ParsedDataset* run_dataset(const std::string& model_file);
    // Turntable and first person turn about the scene's up, which a model in
    // its run's training frame need not have as +Z.
    void adopt_run_up(Model& m);
    struct RunDataset {
        std::thread worker;
        std::atomic<bool> done{false};
        std::unique_ptr<ParsedDataset> ds;
        double up[3] = {0, 0, 1};
        ~RunDataset() { if (worker.joinable()) worker.join(); }
    };
    std::map<std::string, std::unique_ptr<RunDataset>> _run_datasets;
    // Files the editor saved moved this session, by path: how far each now is
    // from the frame its run trained in. The file itself records nothing.
    std::map<std::string, spirula::Sim3> _saved_moves;

    EditSession _edit;
    int _edit_index = -1;
    render::RenderSession _render;
    int _render_index = -1;
    std::unique_ptr<Model> _inspection;
    void release_inspection();
    void draw_inspection(const std::string& path, ImVec2 avail);
    bool _render_when_ready = false;
    std::string _render_project;
    // The render panel is the one showing, when both are open on a pane.
    bool _render_on_top = false;
    // Which edit revision the splats' survivors were copied at.
    uint64_t _alive_rev = 0;
    std::shared_ptr<const std::vector<uint8_t>> _alive;
    bool _edit_when_ready = false;
    std::function<void()> _discard_then;
    bool _ask_discard = false;
    std::thread _edit_worker;
    std::atomic<bool> _edit_loading{false};
    std::unique_ptr<EditDoc> _edit_pending;
    std::string _edit_error;

    // Which reading of which file: a pane reloaded or replaced meanwhile has
    // no use for the answer.
    struct AlignJob {
        uint64_t load_id = 0;
        std::vector<float> points;
        bool estimate_scale = true;
        spirula::RegisterResult result;
        bool done = false;
    };
    uint64_t _align_first_load = 0;
    std::thread _align_worker;
    std::atomic<bool> _align_busy{false};
    std::atomic<bool> _align_cancel{false};
    std::vector<AlignJob> _align_jobs;   // the worker's while _align_busy

    std::vector<std::string> _recents;
    std::vector<std::string> _log;
    std::function<void()> _pick_file;
    std::function<std::vector<std::string>(const std::string&)> _siblings_of;
    std::function<void(const std::string&)> _on_model_saved;
    std::function<void(const std::string&)> _on_export;
};

}  // namespace gui
