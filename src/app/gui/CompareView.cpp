// CompareView.cpp -- see CompareView.h.

#include "app/gui/CompareView.h"

#include "app/gui/Layout.h"
#include "app/gui/Ui.h"
#include "app/gui/ViewBookmarks.h"
#include "app/gui/edit/MeshDoc.h"
#include "app/gui/edit/PointsDoc.h"
#include "app/gui/edit/SplatDoc.h"
#include "app/gui/render/ModelSource.h"
#include "checkpoint/SplatFormats.h"
#include "checkpoint/SplatPly.h"
#include "core/Camera.h"
#include "core/HostMemory.h"
#include "backend/api/BackendRuntime.h"
#include "data/Json.h"
#include "engine/Engine.h"
#include "i18n/catalog/Edit.h"
#include "i18n/catalog/Gui.h"
#include "i18n/catalog/ModelExport.h"
#include "i18n/catalog/Render.h"

#include "imgui.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>

namespace fs = std::filesystem;
namespace msg = spirula::i18n::msg::gui;
namespace emsg = spirula::i18n::msg::edit;
namespace rmsg = spirula::i18n::msg::render;
namespace xmsg = spirula::i18n::msg::model_export;

namespace gui {

namespace {

std::string promotion_error(const SplatViewer& source, bool editing) {
    const uint64_t count = uint64_t(source.num_splats());
    const uint64_t rest = uint64_t((source.sh_degree()+1)*(source.sh_degree()+1)-1);
    const uint64_t available = spirula::availableCommitBytes();
    if (editing && available && count*(112+12*rest)+(256ull<<20) > available*3/4)
        return msg::viewer_hardware_edit_memory.get();
    const auto memory = backend::memory_usage();
    // World attributes at minimum SH8 precision plus projection records, AABBs and depth.
    if (memory.has_total && count*(96+3*rest) > memory.total_bytes)
        return msg::viewer_hardware_compute_memory.get();
    return {};
}

// Hand placement (X then Y then Z rotation, uniform scale, translation) as Sim3.
spirula::Sim3 hand_placement(const float euler_deg[3], float scale,
                             const float offset[3]) {
    const double k = 3.14159265358979323846 / 180.0;
    const double cx = std::cos(euler_deg[0] * k), sx = std::sin(euler_deg[0] * k);
    const double cy = std::cos(euler_deg[1] * k), sy = std::sin(euler_deg[1] * k);
    const double cz = std::cos(euler_deg[2] * k), sz = std::sin(euler_deg[2] * k);
    spirula::Sim3 T;
    T.s = (double)scale;
    T.R[0] = cz*cy; T.R[1] = cz*sy*sx - sz*cx; T.R[2] = cz*sy*cx + sz*sx;
    T.R[3] = sz*cy; T.R[4] = sz*sy*sx + cz*cx; T.R[5] = sz*sy*cx - cz*sx;
    T.R[6] = -sy;   T.R[7] = cy*sx;            T.R[8] = cy*cx;
    for (int r = 0; r < 3; r++) T.t[r] = (double)offset[r];
    return T;
}

std::string fmt_num(double v, int digits) {
    char buf[32];
    std::snprintf(buf, sizeof(buf), "%.*f", digits, v);
    return buf;
}

std::string display_name(const std::string& path) {
    if (path.empty()) return path;
    fs::path p(path);
    // A checkpoint is <run>/step-*.ckpt/splat.ply -- the leaf alone would
    // name every model in the view "splat".
    std::string leaf = p.filename().string();
    std::string parent = p.parent_path().filename().string();
    return parent.empty() ? leaf : parent + "/" + leaf;
}

}  // namespace


CompareView::~CompareView() { close(); }

void CompareView::take_engine() {
    if (_engine_taken) return;
    std::lock_guard<std::mutex> lk(_engine_mutex);
    engine_reset();
    _engine_taken = true;
    _overlay_key.clear();
}

int CompareView::claim_slot() {
    for (int i = 0; i < kMaxEngineScenes - 5; i++)
        if (!(_slots_used & (1u << i))) {
            _slots_used |= 1u << i;
            return i;
        }
    return -1;
}

void CompareView::open(const std::string& path) {
    close();
    add(path);
}

void CompareView::add(const std::string& path,
                      const spirula::i18n::Msg* title) {
    if (path.empty() || full()) return;
    take_engine();
    auto m = std::make_unique<Model>();
    m->path = path;
    m->title = title;
    m->slot = claim_slot();
    m->load_id = ++_loads;
    m->uid = ++_uids;
    m->src.open(path, m->slot, &_engine_mutex);
    _models.push_back(std::move(m));
}

int CompareView::index_of(const std::string& path) const {
    for (int i = 0; i < count(); i++)
        if (_models[(size_t)i]->path == path) return i;
    return -1;
}

std::vector<std::string> CompareView::paths() const {
    std::vector<std::string> out;
    for (const auto& m : _models) out.push_back(m->path);
    return out;
}

int CompareView::primary_pane() const {
    if (_render_index >= 0 && _render_index < count()) return _render_index;
    if (_edit_index >= 0 && _edit_index < count()) return _edit_index;
    return count() > 0 ? 0 : -1;
}

CompareView::PaneSource CompareView::pane_source(int index) {
    PaneSource p;
    if (index < 0 || index >= count()) return p;
    Model& m = *_models[(size_t)index];
    p.ready = m.src.ready();
    p.asked = m.path;
    p.file = m.src.file();
    p.splats = m.src.kind() == SplatViewer::Kind::Splats;
    if (m.src.kind() == SplatViewer::Kind::Points) p.dataset = m.src.dataset_dir();
    return p;
}

void CompareView::reload_volume(const std::string& file) {
    for (auto& m : _models)
        if (m->attached && m->src.kind() == SplatViewer::Kind::Splats && m->src.file() == file)
            bind_file_volume(m->panel, m->path, m->src.file(), file_to_norm_of(*m));
}

void CompareView::set_shown(const std::string& path, bool on,
                            const spirula::i18n::Msg* title) {
    const int at = index_of(path);
    if (on == (at >= 0)) return;
    if (on) add(path, title);
    else _pending_remove = at;
}

void CompareView::remove(int index) {
    if (index < 0 || index >= count()) return;
    if (_render_index == index) end_render();
    else if (_render_index > index) _render_index--;
    if (_edit_index == index) end_edit(false);
    else if (_edit_index > index) _edit_index--;
    if (index == 0 && count() > 1) rebase_alignment(1);
    Model& m = *_models[index];
    m.panel.detach();
    m.panel.destroy_gl();
    m.src.close();
    if (m.slot >= 0) _slots_used &= ~(1u << m.slot);
    _models.erase(_models.begin() + index);
    // The first model defines the shared frame; losing it re-frames the rest.
    if (index == 0) _overlay_key.clear();
}

void CompareView::rebase_alignment(int index) {
    Model& first = *_models[(size_t)index];
    const spirula::Sim3 back = file_to_first_of(first).inverse();
    first.file_to_first = spirula::Sim3();
    if (back.is_identity()) return;
    for (int i = 0; i < count(); i++)
        if (i != index) _models[(size_t)i]->file_to_first = back * _models[(size_t)i]->file_to_first;
}

void CompareView::move(int index, int dir) {
    const int to = index + dir;
    if (index < 0 || index >= count() || to < 0 || to >= count()) return;
    if (_edit_index == index) _edit_index = to;
    else if (_edit_index == to) _edit_index = index;
    if (_render_index == index) _render_index = to;
    else if (_render_index == to) _render_index = index;
    if (index == 0 || to == 0) rebase_alignment(index == 0 ? to : index);
    std::swap(_models[index], _models[to]);
    if (index == 0 || to == 0) _overlay_key.clear();
}

void CompareView::close() {
    cancel_auto_align();
    _render_when_ready = false;
    _render_project.clear();
    end_render();
    _run_datasets.clear();
    end_edit(/*reload_panes=*/false);
    // No destroy_gl here: close() also runs from the destructor, by which
    // point the GL context may be gone. GuiApp::shutdown calls destroy_gl()
    // while it is still current.
    for (auto& m : _models) {
        m->panel.detach();
        m->src.close();
    }
    _models.clear();
    _slots_used = 0;
    _overlay_key.clear();
    _pending_remove = -1;
    _pending_move = 0;
    if (_engine_taken) {
        std::lock_guard<std::mutex> lk(_engine_mutex);
        engine_reset();
        _engine_taken = false;
    }
}

void CompareView::destroy_gl() {
    release_inspection();
    for (auto& m : _models) {
        m->panel.detach();
        m->panel.destroy_gl();
    }
}

std::vector<std::string> CompareView::drain_log() {
    std::vector<std::string> out;
    for (auto& m : _models)
        for (auto& s : m->src.drain_log()) out.push_back(std::move(s));
    if (_inspection)
        for (auto& s : _inspection->src.drain_log()) out.push_back(std::move(s));
    for (auto& s : _edit.drain_log()) out.push_back(std::move(s));
    for (auto& s : _render.drain_log()) out.push_back(std::move(s));
    for (auto& s : _log) out.push_back(std::move(s));
    _log.clear();
    // Written by the loader thread, which clears `_edit_loading` after it.
    if (!_edit_loading.load() && !_edit_error.empty()) {
        out.push_back(spirula::i18n::format(emsg::edit_failed, {_edit_error}));
        _edit_error.clear();
    }
    return out;
}


// ---------------------------------------------------------------------------
// Attach + placement
// ---------------------------------------------------------------------------

void CompareView::attach(Model& m) {
    if (m.src.kind() == SplatViewer::Kind::Splats && m.src.hardware() && !HardwareSplatRenderer::available()) {
        m.src.open(m.path, m.slot, &_engine_mutex, 0);
        return;
    }
    switch (m.src.kind()) {
        case SplatViewer::Kind::Points:
            // A reconstruction has cameras worth seeing; a loose point file
            // has none, so the controls for them are offered on the first.
            m.panel.attach_preview_data(m.src.points(), m.src.post(),
                                        m.src.scene_key(), 1.0f,
                                        m.src.post().n_post > 0);
            break;
        case SplatViewer::Kind::Mesh:
            m.panel.attach_preview_mesh(m.src.mesh(), m.src.mesh_to_normalized(),
                                        m.src.scene_key());
            break;
        default:
            if (m.src.hardware())
                m.panel.attach_hardware(m.src.render_config(), m.src.file(), m.src.scene_key(),
                                        m.src.frame_center(), m.src.frame_unit());
            else
                m.panel.attach_scene(m.src.render_config(), m.src.make_hooks(), m.src.scene_key());
            // A file being looked at can be drawn a different way than it was
            // trained; a training session cannot, so only this path offers the
            // controls.
            m.panel.enable_scene_options(
                m.src.render_config().primitive, m.src.sh_degree(), m.src.sb_lobes(),
                m.src.gamut(), m.src.transfer(), m.src.linear_color(),
                [&m](const char* g, int t, bool lin) {
                    m.src.set_color_space(g, t, lin);
                },
                [&m] { m.src.release_screen_buffers(); });
            break;
    }
    bind_file_views(m.panel, m.path, m.src.file(), file_to_norm_of(m));
    const auto moved = _saved_moves.find(m.src.file());
    m.moved = moved == _saved_moves.end() ? spirula::Sim3() : moved->second;
    if (m.src.kind() == SplatViewer::Kind::Splats)
        bind_file_volume(m.panel, m.path, m.src.file(), file_to_norm_of(m));
    else
        m.panel.set_viewing_volume({}, spirula::Sim3());
    m.attached = true;
    m.up_known = false;
    if (&m == _inspection.get()) return;
    // Land on whatever the panes already showing are looking at, so a model
    // added to a view in progress does not arrive facing somewhere else.
    for (auto& o : _models)
        if (o.get() != &m && o->attached) {
            m.panel.sync_view_from(o->panel);
            break;
        }
}

void CompareView::ensure_viewer_overlay() {
    if (_models.empty()) return;
    SplatViewer& ref = _models[0]->src;
    if (!ref.ready()) return;
    const std::string key = ref.scene_key();
    if (key == _overlay_key) return;
    _overlay_key = key;

    // The grid is the FIRST model's, in that model's own coordinates: the
    // models a comparison view holds are meant to be one scene, so one grid
    // serves them all and the panes stay comparable.
    const float unit = ref.frame_unit();
    const float radius = unit / 1.25f;
    const float* c = ref.frame_center();
    std::lock_guard<std::mutex> lk(_engine_mutex);
    // engine_blit_view refuses to run before engine_viewer_init, and that
    // wants at least one camera -- so a file with none gets a placeholder,
    // sized to nothing and drawn by nothing. The overlay state is the point.
    std::vector<float> intrins{32, 32, 32, 32};
    std::vector<float> dist((size_t)kCameraDistortionParams, 0.0f);
    std::vector<float> c2w{1, 0, 0, c[0],
                           0, 1, 0, c[1],
                           0, 0, 1, c[2]};
    std::vector<int32_t> models_i{0}, w_i{64}, h_i{64},   // 0 = PINHOLE
                         dist_tier{0};                    // 0 = None
    auto one = [](std::vector<int32_t>& v) { return BufferView<1>(v.data(), 4, {1}); };
    engine_viewer_init(one(models_i), BufferView<2>(intrins.data(), 4, {1, 4}),
                       BufferView<2>(dist.data(), 4, {1, kCameraDistortionParams}),
                       one(dist_tier), BufferView<3>(c2w.data(), 4, {1, 3, 4}),
                       one(w_i), one(h_i),
                       /*camera_size=*/radius * 1e-3f);
    engine_viewer_set_grid(radius, unit);
}

void CompareView::update_placements() {
    if (_models.empty()) return;
    Model& first = *_models[0];
    const bool first_ready = first.src.ready() && first.src.frame_unit() > 1e-20f;
    // A dataset's frame can also be turned, by the parsers' levelling.
    auto file_to_drawn = [this](Model& m) {
        float a[12];
        m.panel.levelling_undone(a);
        return spirula::Sim3::from_3x4(a) * file_to_norm_of(m);
    };
    for (auto& m : _models) {
        spirula::Sim3 base;
        // Alignment is the two frames' difference expressed in the first
        // model's units; both have to be fitted before it means anything.
        if (m->align && m.get() != &first && first_ready && m->src.ready()) {
            const double u0 = first.src.frame_unit();
            const float *c0 = first.src.frame_center(), *ci = m->src.frame_center();
            if (!m->file_to_first.is_identity()) {
                base = file_to_drawn(first) * m->file_to_first * file_to_drawn(*m).inverse();
            } else {
                base.s = m->src.frame_unit() / u0;
                for (int i = 0; i < 3; i++) base.t[i] = ((double)ci[i] - c0[i]) / u0;
            }
        }
        float a[12];
        (hand_placement(m->euler, m->scale, m->offset) * base).to_3x4(a);
        m->panel.set_model_transform(a);
    }
}

void CompareView::poll() {
    // Deferred from the pane menus: removing a model mid-draw would pull the
    // child window out from under the popup that asked for it.
    if (_pending_move) {
        move(_pending_move_index, _pending_move);
        _pending_move = 0;
    }
    if (_pending_remove < 0 && !_pending_remove_uids.empty()) {
        const uint64_t uid = _pending_remove_uids.front();
        _pending_remove_uids.erase(_pending_remove_uids.begin());
        for (int i = 0; i < count(); i++)
            if (_models[(size_t)i]->uid == uid) _pending_remove = i;
    }
    if (_pending_view >= 0) {
        const int to = _pending_view;
        const bool edit = _pending_view_edit;
        _pending_view = -1;
        if (to < count() && _models[(size_t)to]->attached) {
            if (to != _render_index) begin_render(to);
            if (edit && _render_index == to) begin_edit(to);
        }
    }
    if (_pending_remove >= 0) {
        const int gone = _pending_remove;
        _pending_remove = -1;
        // The render's own model: it carries on with the next one open.
        int next = -1;
        for (int i = 0; gone == _render_index && i < count() && next < 0; i++)
            if (i != gone && _models[(size_t)i]->attached) next = i;
        auto drop = [this, gone, next] {
            // Handed on, not left: no autosave notice for a move still open.
            if (next >= 0) end_render(true);
            remove(gone);
            if (next >= 0) begin_render(next > gone ? next - 1 : next);
        };
        if (gone == _edit_index && edit_dirty()) confirm_discard_edits(drop);
        else drop();
    }
    for (int i = 0; i < count(); ++i) {
        auto& m = *_models[(size_t)i];
        if (m.attached && m.src.kind() == SplatViewer::Kind::Splats &&
            !m.src.hardware() && m.src.hardware_supported() && HardwareSplatRenderer::available() &&
            m.panel.allocation_failed() &&
            (i != _edit_index || (!_edit_loading.load() && !edit_dirty())) &&
            (i != _render_index || (!_render.exporting() && !_render.dirty())) && !m.after_compute_load) {
            if (i == _edit_index) end_edit();
            if (i == _render_index) end_render();
            m.action_error = msg::viewer_hardware_recovered.get();
            m.panel.detach();
            m.src.release_screen_buffers();
            m.src.close();
            if (count() == 1) {
                std::lock_guard<std::mutex> lk(_engine_mutex);
                engine_reset(); _overlay_key.clear();
            }
            m.src.open(m.path, m.slot, &_engine_mutex, 1);
            m.attached = false;
        }
    }
    for (auto& m : _models)
        if (!m->attached && m->src.ready()) attach(*m);
    finish_auto_align();
    ensure_viewer_overlay();
    update_placements();
    for (auto& m : _models) adopt_run_up(*m);
    for (int i = 0; i < count(); ++i) {
        auto& m = *_models[(size_t)i];
        if (m.after_compute_load && m.src.state() == SplatViewer::State::Failed) {
            m.action_error = m.src.error();
            m.after_compute_load = 0;
            m.src.open(m.path, m.slot, &_engine_mutex, 1);
            continue;
        }
        if (!m.attached || !m.after_compute_load) continue;
        const int action = m.after_compute_load;
        m.after_compute_load = 0;
        if (action == 1) begin_edit(i);
        else begin_render(i);
    }
    if (_edit_when_ready && _edit_index < 0 && !_edit_loading.load() &&
        !_models.empty() && _models[0]->attached) {
        _edit_when_ready = false;
        begin_edit(0);
    }
    if (_render_when_ready && _render_index < 0 && !_models.empty() &&
        _models[0]->attached) {
        _render_when_ready = false;
        begin_render(0);
    }
    finish_edit_load();
    _edit.set_keys(_render_index < 0);
    _edit.set_others_open(count() > 1);
    if (_edit.active()) _edit.poll();
    sync_placements();
    if (_render_index >= 0) {
        if (_inspection && _render.workspace_path().empty()) release_inspection();
        feed_render();
        _render.poll();
        // A project asked for with the model: now the render has its models.
        if (!_render_project.empty()) {
            _render.open_project(_render_project);
            _render_project.clear();
        }
    }
}


// ---------------------------------------------------------------------------
// Editing
// ---------------------------------------------------------------------------

bool CompareView::edit_dirty() const {
    return _edit_index >= 0 && _edit.active() &&
           const_cast<EditSession&>(_edit).doc()->dirty();
}

void CompareView::confirm_discard_edits(std::function<void()> then) {
    if (!edit_dirty()) {
        if (then) then();
        return;
    }
    _discard_then = std::move(then);
    _ask_discard = true;
}

void CompareView::reload(int index) {
    if (index < 0 || index >= count()) return;
    Model& m = *_models[(size_t)index];
    m.panel.detach();
    m.src.close();
    m.src.open(m.path, m.slot, &_engine_mutex);
    m.load_id = ++_loads;
    m.attached = false;
    if (index == 0) _overlay_key.clear();
}

void CompareView::end_edit(bool reload_panes) {
    _edit_when_ready = false;
    // Whatever the edit did to the other panes goes back with it.
    if (_edit_index >= 0) show_sibling_meshes(_edit_index, FaceCut{});
    if (_edit_worker.joinable()) _edit_worker.join();
    _edit_loading = false;
    _edit_pending.reset();
    // The pane goes back to what it LOADED, and after a save over that file
    // what it loaded is no longer what is on disk.
    const int index = _edit_index;
    const bool stale = _edit.active() && _edit.saved_over_source();
    const bool linked = stale && _edit.doc()->linked_count() > 0;
    // The others followed a placement that is now only in memory, unless it
    // went into the file they were aligned with.
    if (_synced && !stale) {
        static const float kIdentity[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
        for (int i = 0; i < count(); i++)
            if (i != index) _models[(size_t)i]->panel.set_edit_transform(kIdentity);
    }
    _synced = false;
    _edit.close();
    _edit_index = -1;
    // Closing the editor let go of the pane; a render on it takes it back.
    if (_render_index >= 0 && _render_index < count())
        _models[(size_t)_render_index]->panel.set_interactor(&_render);
    if (!stale || !reload_panes) return;
    for (int i = 0; i < count(); i++)
        if (i == index || (linked && _models[(size_t)i]->attached &&
                           _models[(size_t)i]->src.kind() == SplatViewer::Kind::Mesh))
            reload(i);
}

void CompareView::begin_edit(int index) {
    if (index < 0 || index >= count()) return;
    // One panel beside the panes at a time; the render's project is kept.
    end_render(true);
    if (_edit_index == index && _edit.active()) {
        _models[(size_t)index]->panel.set_interactor(&_edit);
        return;
    }
    end_edit();
    Model& m = *_models[index];
    if (!m.src.ready()) return;
    if (m.src.hardware() && m.src.kind() == SplatViewer::Kind::Splats) {
        m.action_error = promotion_error(m.src, true);
        if (!m.action_error.empty()) return;
        m.panel.detach();
        m.src.open(m.path, m.slot, &_engine_mutex, false);
        m.attached = false;
        m.after_compute_load = 1;
        return;
    }
    _edit_index = index;
    _edit_error.clear();
    _edit.set_to_render([this] {
        if (_edit_index >= 0) begin_render(_edit_index);
    });
    // A model saved moved takes its camera projects with it.
    _edit.set_on_saved([this](const std::string& source, const std::string& saved,
                              const spirula::Sim3& placement) {
        std::string dir;
        _render.note_saved(saved, placement);
        if (_edit_index >= 0 && _edit_index < count()) {
            const spirula::Sim3 move = placement * _models[(size_t)_edit_index]->moved;
            if (move.is_identity(1e-9)) _saved_moves.erase(saved);
            else _saved_moves[saved] = move;
        }
        const int n = render::copy_moved_projects(source, saved, placement, dir);
        if (n > 0) _log.push_back(spirula::i18n::format(rmsg::projects_moved, {(long long)n, dir}));
        if (_on_model_saved) _on_model_saved(saved);
    });

    switch (m.src.kind()) {
        case SplatViewer::Kind::Points: {
            ParsedDataset ds = m.src.points();
            PostSplitCameras post = m.src.post();
            const std::string src = m.src.file();
            const std::string dir = m.src.dataset_dir();
            ViewportPanel* panel = &m.panel;
            const std::string key = m.src.scene_key();
            _edit.open(std::make_unique<PointsDoc>(
                           std::move(ds), std::move(post), src, dir,
                           [panel, key](const ParsedDataset& d,
                                        const PostSplitCameras& p,
                                        const uint8_t* cam_sel) {
                               panel->attach_preview_data(d, p, key, 1.0f,
                                                          p.n_post > 0, cam_sel);
                           }),
                       panel);
            break;
        }
        case SplatViewer::Kind::Mesh: {
            meshing::MeshData mesh = m.src.mesh();
            float t2n[12];
            for (int i = 0; i < 12; i++) t2n[i] = m.src.mesh_to_normalized()[i];
            ViewportPanel* panel = &m.panel;
            const std::string key = m.src.scene_key();
            const std::string file = m.src.file();
            auto doc = std::make_unique<MeshDoc>(
                std::move(mesh), file, t2n,
                [panel, key](const meshing::MeshData& d, const float* a) {
                    panel->attach_preview_mesh(d, a, key);
                });
            if (_siblings_of) doc->set_siblings(_siblings_of(file));
            // The panes showing the other outputs of the same run follow the
            // deletions, so one edit is one preview across all of them.
            doc->set_sibling_preview([this, index](const FaceCut& cut) {
                show_sibling_meshes(index, cut);
            });
            _edit.open(std::move(doc), panel);
            break;
        }
        default: {
            // The PLY is read again rather than kept: a viewer that held every
            // open model host-side would double the memory of a comparison
            // nobody is editing.
            const std::string file = m.src.file();
            const int slot = m.src.scene_slot();
            std::mutex* mu = m.src.engine_mutex();
            float t2v[12];
            m.src.to_view_frame(t2v);
            const bool linear = m.src.linear_color();
            _edit_loading = true;
            _edit_worker = std::thread([this, file, slot, mu, t2v, linear] {
                try {
                    spirula::SplatCloud c = spirula::read_splat(file);
                    auto doc = std::make_unique<SplatDoc>(std::move(c), file,
                                                          t2v, slot, mu);
                    doc->set_linear_colour(linear);
                    _edit_pending = std::move(doc);
                } catch (const std::exception& e) {
                    _edit_error = e.what();
                }
                _edit_loading = false;
            });
            break;
        }
    }
}

// ---------------------------------------------------------------------------
// Rendering
// ---------------------------------------------------------------------------

CompareView::Sidebar CompareView::sidebar() const {
    if (_render_index >= 0) return Sidebar::Render;
    if (_edit_index >= 0 && _edit.active()) return Sidebar::Edit;
    return Sidebar::None;
}

void CompareView::begin_render(int index) {
    _render.set_render_engine(&_engine_mutex);
    _render.set_switch_to_edit([this] {
        if (_render_index >= 0) begin_edit(_render_index);
    });
    _render.set_leave([this] { end_render(); });
    _render.set_remove_model([this](int pane) {
        if (pane >= 0 && pane < count()) _pending_remove_uids.push_back(_models[(size_t)pane]->uid);
    });
    _render.set_add_model([this](const std::string& path) {
        if (!full()) add(path);
    });
    _render.set_view_model([this](int pane, bool edit) {
        _pending_view = pane;
        _pending_view_edit = edit;
    });
    if (index < 0 || index >= count() || !_models[(size_t)index]->attached) return;
    // An edit on another pane would be left drawing nowhere.
    if (_edit_index >= 0 && _edit_index != index) {
        confirm_discard_edits([this, index] {
            end_edit();
            begin_render(index);
        });
        return;
    }
    auto& m = *_models[(size_t)index];
    if (m.src.hardware() && m.src.kind() == SplatViewer::Kind::Splats) {
        m.action_error = promotion_error(m.src, false);
        if (!m.action_error.empty()) return;
        m.panel.detach();
        m.src.open(m.path, m.slot, &_engine_mutex, false);
        m.attached = false;
        m.after_compute_load = 2;
        return;
    }
    if (_render_index >= 0 && _render_index != index) end_render(true);
    _render_index = index;
    feed_render();
    _render.open(&_models[(size_t)index]->panel);
}

void CompareView::end_render(bool switching) {
    if (_render_index < 0) return;
    const int index = _render_index;
    release_inspection();
    _render.close(switching);
    _render_index = -1;
    if (index < count()) _models[(size_t)index]->panel.set_image_width(0.0f);
    if (index < count() && _edit_index == index && _edit.active())
        _models[(size_t)index]->panel.set_interactor(&_edit);
}

const ParsedDataset* CompareView::run_dataset(const std::string& model_file) {
    if (model_file.empty()) return nullptr;
    auto it = _run_datasets.find(model_file);
    if (it == _run_datasets.end()) {
        auto rd = std::make_unique<RunDataset>();
        RunDataset* r = rd.get();
        r->worker = std::thread([r, model_file] {
            try {
                // config.json sits in the run folder: beside a mesh, one up
                // from a checkpoint's splat.ply.
                const fs::path f = fs::u8path(model_file);
                fs::path run;
                std::error_code ec;
                for (fs::path d : {f.parent_path(), f.parent_path().parent_path()})
                    if (fs::is_regular_file(d / "config.json", ec)) { run = d; break; }
                if (run.empty()) { r->done = true; return; }
                const JsonValue cfg = json_parse_file((run / "config.json").string());
                const JsonValue* data = cfg.find("data");
                if (!data || data->as_string().empty()) { r->done = true; return; }
                fs::path dir = fs::u8path(data->as_string());
                if (dir.is_relative()) dir = run / dir;
                DatasetParserConfig pc;
                pc.require_image_files = false;
                for (auto [key, field] : {std::pair{"metashape_xml", &pc.metashape_xml},
                                          std::pair{"metashape_ply", &pc.metashape_ply},
                                          std::pair{"metashape_psx", &pc.metashape_psx}})
                    if (const JsonValue* v = cfg.find(key); v && v->type == JsonValue::Type::String)
                        *field = v->as_string();
                auto ds = std::make_unique<ParsedDataset>(parse_dataset(dir.string(), pc, ""));
                // The run may have trained in a frame of its own; its
                // scene_transform.json says how to get there.
                spirula::Sim3 t;
                if (fs::is_regular_file(run / "scene_transform.json", ec)) {
                    const JsonValue st = json_parse_file((run / "scene_transform.json").string());
                    const JsonValue* tw = st.find("train_from_world");
                    const JsonValue* m = tw ? tw->find("matrix_3x4_flat_row_major") : nullptr;
                    if (m && m->is_array() && m->arr.size() == 12) {
                        double a[12];
                        for (int k = 0; k < 12; k++) a[k] = m->arr[(size_t)k].as_double();
                        t = spirula::Sim3::from_3x4(a);
                    }
                }
                for (int64_t i = 0; i < ds->num_cameras; i++) {
                    float* M = &ds->c2w[(size_t)i * 12];
                    double R[9], p[3] = {M[3], M[7], M[11]}, q[3];
                    for (int r2 = 0; r2 < 3; r2++)
                        for (int c = 0; c < 3; c++) {
                            double v = 0.0;
                            for (int k = 0; k < 3; k++) v += t.R[r2*3+k] * M[k*4+c];
                            R[r2*3+c] = v;
                        }
                    t.apply(p, q);
                    for (int r2 = 0; r2 < 3; r2++) {
                        for (int c = 0; c < 3; c++) M[r2*4+c] = (float)R[r2*3+c];
                        M[r2*4+3] = (float)q[r2];
                    }
                }
                // The parsers' guess at up (DatasetParser.h normalized_rotation),
                // in the model's frame.
                const double up_w[3] = {ds->normalized_rotation[6], ds->normalized_rotation[7],
                                        ds->normalized_rotation[8]};
                t.rotate(up_w, r->up);
                r->ds = std::move(ds);
            } catch (const std::exception&) {
            }
            r->done = true;
        });
        _run_datasets[model_file] = std::move(rd);
        return nullptr;
    }
    RunDataset& r = *it->second;
    if (!r.done.load()) return nullptr;
    if (r.worker.joinable()) r.worker.join();
    return r.ds.get();
}

void CompareView::adopt_run_up(Model& m) {
    if (!m.attached || m.up_known) return;
    if (m.src.kind() != SplatViewer::Kind::Splats) { m.up_known = true; return; }
    const std::string& file = m.src.file();
    // A file that records its up needs no dataset read.
    if (float u[3]; spirula::splat_ply_up(file, u)) {
        m.up_known = true;
        const double in_file[3] = {u[0], u[1], u[2]};
        double in_model[3];
        file_to_norm_of(m).rotate(in_file, in_model);
        m.panel.set_model_up(in_model);
        return;
    }
    const ParsedDataset* ds = run_dataset(file);
    const auto it = _run_datasets.find(file);
    if (it == _run_datasets.end() || !it->second->done.load()) return;
    m.up_known = true;
    if (!ds) return;
    double in_file[3], in_model[3];
    m.moved.rotate(it->second->up, in_file);
    file_to_norm_of(m).rotate(in_file, in_model);
    m.panel.set_model_up(in_model);
}

void CompareView::feed_render() {
    if (_render_index < 0 || _render_index >= count()) return;
    std::vector<int> order{_render_index};
    for (int i = 0; i < count(); i++)
        if (i != _render_index) order.push_back(i);
    std::vector<render::SourceInfo> out;
    for (int i : order) {
        Model& m = *_models[(size_t)i];
        if (!m.attached || !m.src.ready()) continue;
        render::SourceInfo si;
        si.path = m.path;
        si.load_id = m.load_id;
        si.uid = m.uid;
        si.pane = i;
        si.name = display_name(m.src.file().empty() ? m.path : m.src.file());
        si.view = render::source_view_of(m.src);
        render::SourceView& v = si.view;
        switch (v.kind) {
            case render::SourceView::Points: {
                // Up as the pane shows it: the parsers' guess while it levels
                // the cameras, else the file's own +Z, which a measured or
                // hand-placed frame is known to have.
                const bool level = m.panel.level_cameras();
                si.has_up = level || v.ds->gauge_oriented || v.ds->edited_in_place;
                for (int k = 0; k < 3; k++)
                    si.up[k] = level ? v.ds->normalized_rotation[6 + k] : (k == 2 ? 1.0 : 0.0);
                break;
            }
            case render::SourceView::Mesh:
                si.dataset = run_dataset(m.src.file());
                si.dataset_to_file = m.moved;
                break;
            default:
                si.dataset = run_dataset(v.file);
                si.dataset_to_file = m.moved;
                // Splats deleted in the editor stay deleted in the render,
                // even while an effect rewrites the others.
                if (_edit_index == i && _edit.active() &&
                    _edit.doc()->kind() == EditDoc::Kind::Splats) {
                    if (!_alive || _alive_rev != _edit.doc()->revision()) {
                        _alive = std::make_shared<const std::vector<uint8_t>>(
                            _edit.doc()->alive_of(0));
                        _alive_rev = _edit.doc()->revision();
                    }
                    v.alive = _alive;
                }
                break;
        }
        float e[12];
        m.panel.edit_transform(e);
        // The poses are in the primary model's coordinates, which an
        // auto-aligned model's file does not share.
        v.norm_to_world = file_to_first_of(*_models[(size_t)_render_index]).inverse() *
                          file_to_first_of(m) * v.norm_to_world * spirula::Sim3::from_3x4(e);
        out.push_back(std::move(si));
    }
    for (render::SourceInfo& si : out) {
        if (si.has_up || !si.dataset) continue;
        const auto it = _run_datasets.find(si.view.file.empty() ? si.path : si.view.file);
        if (it == _run_datasets.end()) continue;
        si.has_up = true;
        for (int k = 0; k < 3; k++) si.up[k] = it->second->up[k];
    }
    if (out.empty()) return;
    float base[12];
    _models[(size_t)_render_index]->panel.base_transform(base);
    _render.set_world_to_shared(spirula::Sim3::from_3x4(base) * out[0].view.file_to_norm);
    _render.set_sources(std::move(out));
}

spirula::Sim3 CompareView::file_to_norm_of(Model& m) {
    switch (m.src.kind()) {
        case SplatViewer::Kind::Points: {
            double T[16], A[16], a[12];
            for (int k = 0; k < 16; k++) T[k] = m.src.points().train_to_normalized[k];
            dsparse::invert_affine4x4(T, A);
            for (int k = 0; k < 12; k++) a[k] = A[k];
            return spirula::Sim3::from_3x4(a);
        }
        case SplatViewer::Kind::Mesh:
            return spirula::Sim3::from_3x4(m.src.mesh_to_normalized());
        default: {
            float t[12];
            m.src.to_view_frame(t);
            return spirula::Sim3::from_3x4(t);
        }
    }
}

// The edited model's placement, carried through the first model's coordinates
// into each file's own, shown on the others too while the editor asks for it.
void CompareView::sync_placements() {
    static const float kIdentity[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
    const bool want = _edit.active() && _edit.sync_others() && _edit_index >= 0 &&
                      _edit_index < count();
    if (!want) {
        if (_synced)
            for (int i = 0; i < count(); i++)
                if (i != _edit_index) _models[(size_t)i]->panel.set_edit_transform(kIdentity);
        _synced = false;
        return;
    }
    Model& a = *_models[(size_t)_edit_index];
    if (!a.attached) return;
    float e[12];
    a.panel.edit_transform(e);
    const spirula::Sim3 fa = file_to_norm_of(a);
    const spirula::Sim3 ta = file_to_first_of(a) * fa.inverse();
    const spirula::Sim3 placement = ta * spirula::Sim3::from_3x4(e) * ta.inverse();
    for (int i = 0; i < count(); i++) {
        Model& m = *_models[(size_t)i];
        if (i == _edit_index || !m.attached) continue;
        const spirula::Sim3 f = file_to_norm_of(m) * file_to_first_of(m).inverse();
        float out[12];
        (f * placement * f.inverse()).to_3x4(out);
        m.panel.set_edit_transform(out);
    }
    _synced = true;
}

// Every other mesh pane, filtered by the same face set. They keep their own
// colours: what they share with the edited one is the surface, not the tint.
void CompareView::show_sibling_meshes(int except, const FaceCut& cut) {
    meshing::MeshData tmp;
    for (int i = 0; i < count(); i++) {
        if (i == except) continue;
        Model& m = *_models[(size_t)i];
        if (!m.attached || m.src.kind() != SplatViewer::Kind::Mesh) continue;
        if (cut.empty())
            m.panel.attach_preview_mesh(m.src.mesh(), m.src.mesh_to_normalized(),
                                        m.src.scene_key());
        else {
            mesh_drop_faces(m.src.mesh(), cut, tmp);
            m.panel.attach_preview_mesh(tmp, m.src.mesh_to_normalized(),
                                        m.src.scene_key());
        }
    }
}

void CompareView::finish_edit_load() {
    if (_edit_loading.load() || !_edit_worker.joinable()) return;
    _edit_worker.join();
    if (_edit_pending && _edit_index >= 0 && _edit_index < count())
        _edit.open(std::move(_edit_pending), &_models[_edit_index]->panel);
    else
        _edit_index = -1;
    _edit_pending.reset();
}

void CompareView::cancel_auto_align() {
    _align_cancel = true;
    if (_align_worker.joinable()) _align_worker.join();
    _align_busy = false;
    _align_jobs.clear();
}

bool CompareView::can_auto_align(int index) const {
    return index > 0 && index < count() && !_align_busy.load() && _models[0]->src.ready() &&
           _models[(size_t)index]->src.ready();
}

void CompareView::start_auto_align(const std::vector<int>& indices) {
    cancel_auto_align();
    for (int i : indices) {
        if (!can_auto_align(i)) continue;
        Model& m = *_models[(size_t)i];
        m.align_status.clear();
        m.align_failed = false;
        AlignJob job;
        job.load_id = m.load_id;
        job.points = m.src.align_points();
        job.estimate_scale = m.align_scale;
        _align_jobs.push_back(std::move(job));
    }
    if (_align_jobs.empty()) return;
    _align_first_load = _models[0]->load_id;
    _align_cancel = false;
    _align_busy = true;
    _align_worker = std::thread([this, dst = _models[0]->src.align_points()] {
        for (AlignJob& job : _align_jobs) {
            spirula::RegisterOptions opt;
            opt.estimate_scale = job.estimate_scale;
            opt.cancel = &_align_cancel;
            job.result = spirula::register_clouds(job.points.data(), (int64_t)job.points.size() / 3,
                                                  dst.data(), (int64_t)dst.size() / 3, opt);
            if (_align_cancel.load()) break;
            job.done = true;
        }
        _align_busy = false;
    });
}

void CompareView::finish_auto_align() {
    if (_align_busy.load() || !_align_worker.joinable()) return;
    _align_worker.join();
    const std::vector<AlignJob> jobs = std::move(_align_jobs);
    _align_jobs.clear();
    if (_models.empty()) return;
    // The panes may have been reordered since: file_to_first_of says where the
    // model these were aligned to is now.
    const auto first = std::find_if(_models.begin(), _models.end(), [this](const auto& m) {
        return m->load_id == _align_first_load;
    });
    if (first == _models.end()) return;
    for (const AlignJob& job : jobs) {
        const auto at = std::find_if(_models.begin(), _models.end(), [&job](const auto& m) {
            return m->load_id == job.load_id;
        });
        if (!job.done || at == _models.end() || at == _models.begin()) continue;
        Model& m = **at;
        m.align_failed = !job.result.ok;
        if (job.result.ok) {
            // It is between the files as they are now: a move that another
            // pane's save left these following is in it already.
            static const float kIdentity[12] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0};
            for (int i = 0; i < count(); i++)
                if (i != _edit_index) _models[(size_t)i]->panel.set_edit_transform(kIdentity);
            m.align = true;
            m.file_to_first = file_to_first_of(**first) * job.result.T;
            for (int k = 0; k < 3; k++) m.offset[k] = m.euler[k] = 0.0f;
            m.scale = 1.0f;
            m.align_status = spirula::i18n::format(
                msg::compare_align_result,
                {fmt_num(m.file_to_first.s, 4), fmt_num(job.result.overlap * 100.0, 0)});
        } else {
            m.align_status = msg::compare_align_failed.get();
        }
        _log.push_back(display_name(m.src.file()) + ": " + m.align_status);
    }
}


// ---------------------------------------------------------------------------
// Draw
// ---------------------------------------------------------------------------

void CompareView::draw_toolbar() {
    if (_ask_discard) {
        ui::OpenPopup(emsg::discard_title);
        _ask_discard = false;
    }
    ImGui::SetNextWindowSize(ImVec2(px(540.0f), 0.0f), ImGuiCond_Appearing);
    if (ui::BeginPopupModal(emsg::discard_title)) {
        const std::string what =
            _edit.active() ? display_name(_edit.doc()->source_path()) : "";
        ui::TextWrapped(emsg::discard_body, {what});
        auto finish = [this] {
            std::function<void()> then;
            then.swap(_discard_then);
            end_edit();
            ImGui::CloseCurrentPopup();
            if (then) then();
        };
        // One meshing run wrote the same surface several times over; leaving
        // the editor is the last chance to say how far the edit reaches.
        EditDoc* d = _edit.doc();
        const int linked = d ? d->linked_count() : 0;
        if (linked > 0) ui::TextDisabledWrapped(emsg::mesh_link_edits_help);
        _edit.draw_dense_choice();
        // Waited for, so the pane reads back what was written; a save that
        // failed keeps the editor open with its error.
        auto save = [this, d, &finish] {
            _edit.save_in_place();
            _edit.wait_for_save();
            if (d && d->dirty()) {
                _discard_then = nullptr;
                ImGui::CloseCurrentPopup();
            } else {
                finish();
            }
        };
        ImGui::BeginDisabled(!_edit.can_save_in_place());
        if (linked > 0) {
            if (ui::Button(emsg::save_this_only)) {
                d->set_linked(false);
                save();
            }
            ImGui::SameLine();
            if (ui::Button(emsg::save_all_files, {(long long)(linked + 1)})) {
                d->set_linked(true);
                save();
            }
        } else if (ui::Button(emsg::save_over)) {
            save();
        }
        ImGui::EndDisabled();
        if (linked == 0) ImGui::SameLine();
        ImGui::BeginDisabled(!_edit.can_save_copy());
        if (ui::Button(emsg::save_copy)) {
            // The picker outlives this popup, and the answer comes back to
            // the still-open document; leaving is the user's next move.
            _edit.ask_save_copy();
            _discard_then = nullptr;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ui::Button(emsg::discard_yes)) finish();
        ImGui::SameLine();
        if (ui::Button(emsg::discard_no)) {
            _discard_then = nullptr;
            ImGui::CloseCurrentPopup();
        }
        ImGui::EndPopup();
    }
    ImGui::BeginDisabled(full());
    if (ui::IconTextButton(msg::compare_add_model, Icon::Plus, ui::Tone::Ghost))
        ImGui::OpenPopup("##addmodel");
    ImGui::EndDisabled();
    ui::help_on_hover_disabled(full() ? msg::compare_full
                                      : msg::compare_add_model_help);
    if (ImGui::BeginPopup("##addmodel")) {
        if (ui::MenuItem(msg::compare_from_file) && _pick_file) _pick_file();
        int shown = 0;
        for (const std::string& r : _recents) {
            if (shown++ >= 10) break;
            if (shown == 1) ImGui::Separator();
            ImGui::PushID(shown);
            if (ui::MenuItemRaw(display_name(r).c_str())) add(r);
            ui::help_on_hover_raw(r.c_str());
            ImGui::PopID();
        }
        ImGui::EndPopup();
    }
    if (count() > 1) {
        ImGui::SameLine();
        ImGui::BeginDisabled(_wipe);
        ui::Checkbox(msg::compare_link_views, &_link);
        ImGui::EndDisabled();
        ui::help_on_hover(msg::compare_link_views_help);
        ImGui::SameLine();
        if (ui::Checkbox(msg::compare_wipe, &_wipe) && _wipe) _link = true;
        ui::help_on_hover(msg::compare_wipe_help);
        ImGui::SameLine();
        std::vector<int> targets;
        for (int i = 1; i < count(); i++)
            if (can_auto_align(i)) targets.push_back(i);
        ImGui::BeginDisabled(targets.empty());
        if (ui::IconTextButton(_align_busy.load() ? msg::compare_aligning : msg::compare_auto_align,
                               Icon::Target))
            start_auto_align(targets);
        ImGui::EndDisabled();
        ui::help_on_hover_disabled(msg::compare_auto_align_help);
    }
}

void CompareView::draw_placement_popup(int index) {
    if (!ImGui::BeginPopup("##place")) return;
    Model& m = *_models[index];
    const float w = px(240.0f);
    if (index > 0) {
        ui::Checkbox(msg::compare_align_first, &m.align);
        ui::help_on_hover(msg::compare_align_first_help);
        ImGui::BeginDisabled(!can_auto_align(index));
        if (ui::IconTextButton(_align_busy.load() ? msg::compare_aligning : msg::compare_auto_align_pane,
                               Icon::Target))
            start_auto_align({index});
        ImGui::EndDisabled();
        ui::help_on_hover_disabled(msg::compare_auto_align_pane_help);
        ImGui::SameLine();
        ui::Checkbox(msg::compare_match_scale, &m.align_scale);
        ui::help_on_hover(msg::compare_match_scale_help);
        if (!m.align_status.empty()) ui::TextDisabledRaw(m.align_status);
    }
    ImGui::SetNextItemWidth(w);
    ui::SliderFloat3(msg::compare_position, m.offset, -3.0f, 3.0f, "%.3f");
    ImGui::SetNextItemWidth(w);
    ui::SliderFloat3(msg::compare_rotation, m.euler, -180.0f, 180.0f, "%.1f");
    ImGui::SetNextItemWidth(w);
    ui::SliderFloat(msg::compare_size, &m.scale, 0.1f, 10.0f, "%.3f");
    if (ui::IconTextButton(msg::compare_reset_placement, Icon::Reset)) {
        for (int i = 0; i < 3; i++) m.offset[i] = m.euler[i] = 0.0f;
        m.scale = 1.0f;
        m.align = true;
        m.file_to_first = spirula::Sim3();
        m.align_failed = false;
        m.align_status.clear();
    }
    ImGui::Separator();
    // Deferred to the next poll(): this popup lives inside the pane it is
    // about to move or delete.
    ImGui::BeginDisabled(index == 0);
    if (ui::IconTextButton(msg::compare_move_left, Icon::ChevronLeft)) {
        _pending_move_index = index;
        _pending_move = -1;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(index + 1 >= count());
    if (ui::IconTextButton(msg::compare_move_right, Icon::ChevronRight)) {
        _pending_move_index = index;
        _pending_move = 1;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ui::IconTextButton(msg::compare_remove, Icon::Trash)) {
        _pending_remove = index;
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void CompareView::draw_pane(int index, const ImVec2& size, const std::function<void()>& beside) {
    Model& m = *_models[index];
    ImGui::PushID(index);
    ImGui::BeginChild("##pane", size, ImGuiChildFlags_Borders);

    if (ui::ButtonRaw("...##place")) ImGui::OpenPopup("##place");
    ui::help_on_hover(msg::compare_placement_help);
    draw_placement_popup(index);
    ImGui::SameLine();
    if (m.title) {
        ui::Text(*m.title);
    } else {
        const std::string f = m.src.file().empty() ? m.src.path() : m.src.file();
        ui::TextRaw(elide_middle(display_name(f),
                                 ImGui::GetContentRegionAvail().x * 0.6f));
        ui::help_on_hover_raw(f.c_str());
    }
    if (m.src.ready()) {
    #if 0
        if (m.src.kind() == SplatViewer::Kind::Splats && m.src.hardware_supported() &&
            HardwareSplatRenderer::available() && !edit_dirty()) {
            ImGui::SameLine();
            bool hardware = m.src.hardware();
            ImGui::BeginDisabled(_render.exporting());
            if (ui::CheckboxRaw("OpenGL", &hardware)) {
                m.action_error.clear();
                if (index == _edit_index) end_edit(false);
                if (index == _render_index) end_render();
                m.panel.detach();
                m.src.release_screen_buffers();
                m.src.close();
                if (hardware && count() == 1) {
                    std::lock_guard<std::mutex> lk(_engine_mutex);
                    engine_reset(); _overlay_key.clear();
                }
                m.src.open(m.path, m.slot, &_engine_mutex, hardware ? 1 : 0);
                m.attached = false;
            }
            ImGui::EndDisabled();
            ui::help_on_hover(msg::viewer_hardware_help);
        }
    #endif
        // The way in and out of editing lives on the pane it edits: with two
        // models open, which one a toolbar button meant would be a guess.
        ImGui::SameLine();
        // In a mode, its button is the way out of it, so it takes the accent.
        const bool on = _edit_index == index;
        if (ui::IconTextButton(on ? emsg::leave_edit : emsg::enter_edit, on ? Icon::Check : Icon::Pencil,
                               on ? ui::Tone::Primary : ui::Tone::Normal)) {
            if (on) confirm_discard_edits([this] { end_edit(); });
            else    begin_edit(index);
        }
        ui::help_on_hover(emsg::enter_edit_help);
        ImGui::SameLine();
        const bool rendering = _render_index == index;
        ImGui::BeginDisabled(rendering && _render.exporting());
        if (ui::IconTextButton(rendering ? rmsg::leave_render : rmsg::enter_render,
                               rendering ? Icon::Check : Icon::Film,
                               rendering ? ui::Tone::Primary : ui::Tone::Normal)) {
            if (rendering) end_render();
            else begin_render(index);
        }
        ImGui::EndDisabled();
        ui::help_on_hover(rmsg::enter_render_help);
        if (m.src.kind() == SplatViewer::Kind::Splats && _on_export) {
            // It writes the file on disk, which unsaved edits are not in yet.
            ImGui::SameLine();
            const bool unsaved = index == _edit_index && edit_dirty();
            ImGui::BeginDisabled(unsaved);
            if (ui::IconTextButton(xmsg::export_button, Icon::Upload))
                _on_export(m.path.empty() ? m.src.file() : m.path);
            ImGui::EndDisabled();
            ui::help_on_hover_disabled(unsaved ? xmsg::export_save_first : xmsg::menu_export_help);
        }
    }
    if (m.src.ready()) {
        ImGui::SameLine();
        if (m.src.kind() == SplatViewer::Kind::Points)
            ui::TextDisabled(msg::viewer_point_count,
                             {(long long)m.src.num_splats()});
        else if (m.src.kind() == SplatViewer::Kind::Mesh)
            ui::TextDisabled(msg::viewer_mesh_count,
                             {(long long)m.src.num_splats(),
                              (long long)m.src.num_faces()});
        else if (m.src.sb_lobes() > 0)
            ui::TextDisabled(msg::viewer_splat_count_sb,
                             {(long long)m.src.num_splats(),
                              (long long)m.src.sh_degree(),
                              (long long)m.src.sb_lobes()});
        else
            ui::TextDisabled(msg::viewer_splat_count,
                             {(long long)m.src.num_splats(),
                              (long long)m.src.sh_degree()});
    }

    if (!m.action_error.empty()) ui::TextDisabledRaw(m.action_error);
    if (const std::string w = m.src.warning(); m.src.ready() && !w.empty()) {
        ImGui::PushTextWrapPos(0.0f);
        ui::TextColoredRaw(kWarn, w);
        ImGui::PopTextWrapPos();
    }
    if (m.align_failed) ui::TextDisabled(msg::compare_align_failed);

    // The pane's title row already counts its points or triangles.
    m.panel.show_counts(false);
    switch (m.src.state()) {
        case SplatViewer::State::Loading:
            ui::TextDisabled(msg::viewer_loading);
            break;
        case SplatViewer::State::Failed:
            ui::TextColored(kErr, msg::viewer_failed);
            ui::TextDisabledRaw(m.src.error());
            break;
        case SplatViewer::State::Ready:
            // Render mode's hints sit over the view, where their length moves nothing.
            if (_render_index != index && _edit_index == index) {
                if (_edit.active()) _edit.draw_status();
                else if (_edit_loading.load()) ui::TextDisabled(emsg::edit_preparing);
            }
            // Nothing is training, so nothing changes between frames unless
            // the camera does: the viewport renders on demand.
            m.panel.draw(/*training=*/false);
            if (beside) beside();
            break;
        default:
            ui::TextDisabled(msg::viewer_nothing_open);
            break;
    }

    ImGui::EndChild();
    ImGui::PopID();
}

ViewportPanel* CompareView::link_master() {
    for (auto& m : _models)
        if (m->attached && m->panel.dragging()) return &m->panel;
    for (auto& m : _models)
        if (m->attached && m->panel.moved()) return &m->panel;
    return nullptr;
}

void CompareView::release_inspection() {
    if (!_inspection) return;
    _inspection->panel.detach();
    _inspection->panel.destroy_gl();
    _inspection->src.close();
    _inspection.reset();
}

// A library model has its own orbit camera, independent of the project's path.
void CompareView::draw_inspection(const std::string& path, ImVec2 avail) {
    if (_inspection && _inspection->path != path) release_inspection();
    if (!_inspection) {
        _inspection = std::make_unique<Model>();
        _inspection->path = path;
        _inspection->slot = kMaxEngineScenes - 5;
        _inspection->src.open(path, _inspection->slot, &_engine_mutex);
    }
    auto& m = *_inspection;
    if (!m.attached && m.src.ready()) attach(m);
    ImGui::BeginChild("##workspace", avail, ImGuiChildFlags_Borders);
    ui::TextRaw(display_name(path));
    if (m.attached) {
        m.panel.draw(false);
        _render.workspace_view(m.panel, file_to_norm_of(m));
    } else if (m.src.state() == SplatViewer::State::Failed) {
        ui::TextColored(kErr, msg::viewer_failed);
        ui::TextDisabledRaw(m.src.error());
    } else {
        ui::TextDisabled(msg::viewer_loading);
    }
    ImGui::EndChild();
}

void CompareView::draw(float height) {
    const int n = count();
    ImVec2 avail = ImGui::GetContentRegionAvail();
    if (height > 0.0f) avail.y = height;
    if (n == 0) {
        ImGui::Dummy(ImVec2(avail.x, avail.y * 0.4f));
        const char* line = msg::viewer_nothing_open.get();
        float tw = ImGui::CalcTextSize(line).x;
        ImGui::SetCursorPosX(std::max(0.0f, (ImGui::GetWindowWidth() - tw) * 0.5f));
        ui::TextDisabledRaw(line);
        return;
    }

    const ImGuiStyle& st = ImGui::GetStyle();
    const bool wipe = _wipe && n >= 2 && _edit_index < 0 && _render_index < 0 &&
        std::all_of(_models.begin(), _models.end(), [](const auto& m) { return m->attached; });
    // Clearing the active pane's wipe would end its divider drag.
    for (int i = wipe ? 1 : 0; i < n; ++i) _models[i]->panel.set_wipe();
    // Rendering: the primary pane, and the camera's own view where the
    // render panel asks for it. The other models are sources, not panes.
    if (_render_index >= 0 && _render_index < n) {
        const auto path = _render.workspace_path();
        if (!path.empty()) {
            draw_inspection(path, avail);
            return;
        }
        release_inspection();
        using PM = render::RenderSession::PreviewMode;
        const PM mode = _render.preview_mode();
        if (mode == PM::Through) {
            ImGui::BeginChild("##camera", avail, ImGuiChildFlags_Borders);
            _render.draw_preview_pane();
            ImGui::EndChild();
        } else if (mode == PM::Beside) {
            // One pane across the width, its controls over both; under them
            // the view and the camera's picture, a splitter between.
            ViewportPanel& panel = _models[(size_t)_render_index]->panel;
            const float room = std::max(1.0f, avail.x - 2.0f * st.WindowPadding.x - splitter_extent());
            float& share = _render.beside_share();
            float w = std::clamp(room * (1.0f - share), px(160.0f), std::max(px(160.0f), room - px(160.0f)));
            panel.set_image_width(w);
            draw_pane(_render_index, avail, [&] {
                float ix, iy, iw, ih;
                panel.image_rect(ix, iy, iw, ih);
                // Where the splitter's SameLine picks up: the image's right edge.
                ImGui::SetCursorScreenPos(ImVec2(ix + iw, iy));
                ImGui::Dummy(ImVec2(0.0f, ih));
                if (splitter_v("##besidesplit", &w, px(160.0f), room - px(160.0f), ih))
                    share = std::clamp(1.0f - w / room, 0.1f, 0.9f);
                ImGui::BeginChild("##camera", ImVec2(0, ih), ImGuiChildFlags_Borders);
                _render.draw_preview_pane();
                ImGui::EndChild();
            });
        } else {
            _models[(size_t)_render_index]->panel.set_image_width(0.0f);
            draw_pane(_render_index, avail);
        }
        return;
    }
    if (wipe) {
        Model& a = *_models[0];
        if (_wipe_count != n) {
            _wipe_count = n;
            _wipe_splits.resize(n == 4 ? 2 : (size_t)(n - 1));
            for (size_t i = 0; i < _wipe_splits.size(); ++i)
                _wipe_splits[i] = n == 4 ? 0.5f : (float)(i + 1) / n;
        }
        std::vector<ViewportPanel::WipeSource> sources;
        for (auto& m : _models) {
            std::string name = m->title ? std::string(m->title->get()) :
                display_name(m->src.file().empty() ? m->path : m->src.file());
            sources.push_back({&m->panel, std::move(name)});
        }
        a.panel.set_wipe(std::move(sources), &_wipe_splits);
        draw_pane(0, avail);
        float w = 0.0f, h = 0.0f;
        a.panel.last_avail(w, h);
        for (int i = 1; i < n; ++i) {
            auto& panel = _models[(size_t)i]->panel;
            panel.sync_view_from(a.panel);
            if (w > 0.0f && h > 0.0f) panel.render_only(ImVec2(w, h));
        }
    } else if (n <= 3) {
        const float w = (avail.x - st.ItemSpacing.x * (n - 1)) / n;
        for (int i = 0; i < n; i++) {
            if (i) ImGui::SameLine();
            draw_pane(i, ImVec2(w, avail.y));
        }
    } else {
        const float w = (avail.x - st.ItemSpacing.x) * 0.5f;
        const float h = (avail.y - st.ItemSpacing.y) * 0.5f;
        for (int i = 0; i < n; i++) {
            if (i & 1) ImGui::SameLine();
            draw_pane(i, ImVec2(w, h));
        }
    }

    // The link, applied after every pane has handled its input. A pose moves
    // the others when it moves; the navigation mode and speed when edited.
    if (_link && n > 1) {
        ViewportPanel* master = wipe ? &_models[0]->panel : link_master();
        if (master)
            for (auto& m : _models)
                if (&m->panel != master) m->panel.sync_view_from(*master);
        for (auto& src : _models) {
            if (src->panel.nav_edits() == src->nav_edits_seen) continue;
            for (auto& m : _models)
                if (m != src) m->panel.copy_nav_settings(src->panel);
            break;
        }
    }
    for (auto& m : _models) m->nav_edits_seen = m->panel.nav_edits();
}

}  // namespace gui
