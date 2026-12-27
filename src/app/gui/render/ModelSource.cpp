#include "app/gui/render/ModelSource.h"

#include "data/DatasetParser.h"
#include "engine/Engine.h"
#include <algorithm>
#include <filesystem>

namespace gui::render {

SourceView source_view_of(SplatViewer& m) {
    SourceView v;
    v.key = m.scene_key();
    spirula::Sim3 file_to_norm;
    switch (m.kind()) {
        case SplatViewer::Kind::Points: {
            v.kind = SourceView::Points;
            v.ds = &m.points();
            v.post = &m.post();
            double T[16], A[16];
            for (int k = 0; k < 16; k++) T[k] = v.ds->train_to_normalized[k];
            dsparse::invert_affine4x4(T, A);
            double a[12];
            for (int k = 0; k < 12; k++) a[k] = A[k];
            file_to_norm = spirula::Sim3::from_3x4(a);
            break;
        }
        case SplatViewer::Kind::Mesh:
            v.kind = SourceView::Mesh;
            v.mesh = &m.mesh();
            for (int k = 0; k < 12; k++) v.mesh_t2n[k] = m.mesh_to_normalized()[k];
            file_to_norm = spirula::Sim3::from_3x4(m.mesh_to_normalized());
            break;
        default: {
            v.kind = SourceView::Splats;
            float t[12];
            m.to_view_frame(t);
            file_to_norm = spirula::Sim3::from_3x4(t);
            v.cfg = m.render_config();
            v.hooks = m.make_hooks();
            v.file = m.file();
            v.sh_max = m.sh_degree();
            v.gamut = m.gamut();
            v.transfer = m.transfer();
            v.linear = m.linear_color();
            break;
        }
    }
    v.file_to_norm = file_to_norm;
    v.norm_to_world = file_to_norm.inverse();
    return v;
}

namespace fs = std::filesystem;

std::string library_error(const RenderProject& project) {
    for (const auto& shot : project.shots)
        if (shot.source < -1 || shot.source >= (int)project.sources.size()) return "invalid shot source";
    for (const auto& source : project.sources) {
        std::error_code ec;
        if (!fs::exists(fs::u8path(source.path), ec)) return "missing model: " + source.path;
    }
    return {};
}

bool ModelPool::focus(const RenderProject& project, const Trajectory& tr, FrameRenderer& renderer,
                      const std::vector<int>& attached, FocusTrack& track, std::string& error) {
    if (track.done()) return true;
    if (!renderer.depth_pending()) {
        FocusRay ray;
        if (!track.next(ray)) return true;
        const double t = track.asked_time();
        if (!prepare(project, t, renderer, attached, error)) return false;
        renderer.request_depth(ray_ahead(project, tr, mapping, t));
    }
    double depth = 0;
    if (renderer.poll_depth(0.003, depth)) track.answer(depth);
    return track.done();
}

void ModelPool::clear(FrameRenderer& renderer) {
    renderer.set_sources({});
    for (auto& entry : entries) entry = {};
    mapping.clear();
    waiting = false;
}

bool ModelPool::prepare(const RenderProject& project, double time, FrameRenderer& renderer,
                        const std::vector<int>& attached, std::string& error) {
    waiting = true;
    error.clear();
    mapping.assign(project.sources.size(), -1);
    std::vector<SourceView> views = base;
    const auto mix = shot_mix(project.shots, time, project.duration());
    int required[2] = {-1, -1};
    const int shots[2] = {mix.in, mix.out};
    std::string keys[2];
    for (int i = 0; i < 2; ++i) {
        if (project.shots.empty()) {
            if (i == 0) required[i] = 0;
        } else if (shots[i] >= 0) required[i] = project.shots[(size_t)shots[i]].source;
        const int index = required[i];
        if (index < 0) continue;
        if (index >= (int)project.sources.size()) { error = "invalid model reference"; return false; }
        const auto& path = project.sources[(size_t)index].path;
        int runtime = index < (int)attached.size() ? attached[(size_t)index] : -1;
        if (runtime < 0) {
            for (size_t j = 0; j < attached.size() && j < project.sources.size(); ++j)
                if (attached[j] >= 0 && path == project.sources[j].path) { runtime = attached[j]; break; }
        }
        if (runtime >= 0 && runtime < (int)base.size()) {
            if (i == 1 && required[0] >= 0 && index != required[0] &&
                mapping[(size_t)required[0]] == runtime) {
                auto alias = base[(size_t)runtime];
                alias.key += "#" + std::to_string(project.sources[(size_t)index].id);
                runtime = (int)views.size();
                views.push_back(std::move(alias));
            }
            mapping[(size_t)index] = runtime;
            continue;
        }
        std::error_code ec;
        const auto file = fs::u8path(path);
        const auto stamp = fs::last_write_time(file, ec);
        if (ec) { error = path + ": " + ec.message(); return false; }
        keys[i] = path + "|" + std::to_string(stamp.time_since_epoch().count());
    }
    for (auto& e : entries) {
        if (!e.viewer || e.key == keys[0] || e.key == keys[1]) continue;
        if (e.viewer->state() == SplatViewer::State::Loading) return false;
        renderer.set_sources({});
        e = {};
    }
    for (int i = 0; i < 2; ++i) {
        if (keys[i].empty()) continue;
        const auto& path = project.sources[(size_t)required[i]].path;
        int slot = 0;
        while (slot < 2 && entries[slot].key != keys[i]) ++slot;
        if (slot == 2) {
            slot = entries[0].viewer ? 1 : 0;
            if (!engine || entries[slot].viewer) { error = "no free render slot"; return false; }
            auto& e = entries[slot];
            e.key = keys[i];
            e.viewer = std::make_unique<SplatViewer>();
            e.viewer->open(path, kMaxEngineScenes - 2 + slot, engine, 0);
        }
        auto& viewer = *entries[slot].viewer;
        if (viewer.state() == SplatViewer::State::Loading) return false;
        if (!viewer.ready()) { error = path + ": " + viewer.error(); return false; }
        if (i == 1 && required[0] == required[1]) continue;
        mapping[(size_t)required[i]] = (int)views.size();
        auto view = source_view_of(viewer);
        view.key = keys[i] + "#" + std::to_string(project.sources[(size_t)required[i]].id);
        views.push_back(std::move(view));
    }
    for (size_t i = 0; i < mapping.size(); ++i) {
        if (mapping[i] < 0 || project.sources[i].placement.is_identity()) continue;
        auto& view = views[(size_t)mapping[i]];
        view.norm_to_world = project.sources[i].placement * view.norm_to_world;
    }
    renderer.set_sources(views);
    for (int index : mapping)
        if (index >= 0 && !renderer.effects_ready(index)) return false;
    waiting = false;
    return true;
}

}  // namespace gui::render
