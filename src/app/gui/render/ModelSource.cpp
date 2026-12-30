#include "app/gui/render/ModelSource.h"

#include "data/DatasetParser.h"
#include "engine/Engine.h"
#include "i18n/catalog/Render.h"
#include <algorithm>
#include <chrono>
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
namespace msg = spirula::i18n::msg::render;
using spirula::i18n::format;

std::string library_error(const RenderProject& project) {
    for (const auto& shot : project.shots)
        if (shot.source < -1 || shot.source >= (int)project.sources.size()) return msg::cli_no_model.get();
    const auto used = project.used_sources();
    for (size_t i = 0; i < used.size(); ++i) {
        if (!used[i]) continue;
        const auto& source = project.sources[i];
        std::error_code ec;
        if (!fs::exists(fs::u8path(source.path), ec)) return format(msg::project_model_missing, {source.path});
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
    // Keep slot order (and GL resources) stable across cuts in small projects.
    std::vector<int> required;
    if (project.sources.size() <= std::size(entries)) {
        const auto used = project.used_sources();
        for (size_t i = 0; i < used.size(); ++i)
            if (used[i]) required.push_back((int)i);
    } else if (project.shots.empty()) {
        required.push_back(0);
    } else {
        const auto mix = shot_mix(project.shots, time, project.duration());
        for (int shot : {mix.in, mix.out}) {
            if (shot < 0) continue;
            const int index = project.shots[(size_t)shot].source;
            if (index >= 0 && (required.empty() || required.front() != index)) required.push_back(index);
        }
    }
    std::vector<std::string> keys(required.size());
    for (size_t i = 0; i < required.size(); ++i) {
        const int index = required[i];
        if (index >= (int)project.sources.size()) { error = msg::cli_no_model.get(); return false; }
        const auto& path = project.sources[(size_t)index].path;
        int runtime = index < (int)attached.size() ? attached[(size_t)index] : -1;
        if (runtime < 0) {
            for (size_t j = 0; j < attached.size() && j < project.sources.size(); ++j)
                if (attached[j] >= 0 && path == project.sources[j].path) { runtime = attached[j]; break; }
        }
        if (runtime >= 0 && runtime < (int)base.size()) {
            if (std::find(mapping.begin(), mapping.end(), runtime) != mapping.end()) {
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
        if (ec) { error = format(msg::project_model_missing, {path}); return false; }
        // libc++ can use 128-bit file times. Keep the subsecond ticks in the cache key.
        const auto elapsed = stamp.time_since_epoch();
        const auto seconds = std::chrono::duration_cast<std::chrono::seconds>(elapsed);
        const auto ticks = (elapsed - seconds).count();
        keys[i] = path + "|" + std::to_string(seconds.count()) + ":" +
                  std::to_string(static_cast<long long>(ticks));
    }
    for (auto& e : entries) {
        if (!e.viewer || std::find(keys.begin(), keys.end(), e.key) != keys.end()) continue;
        if (e.viewer->state() == SplatViewer::State::Loading) return false;
        renderer.set_sources({});
        e = {};
    }
    for (size_t i = 0; i < required.size(); ++i) {
        if (keys[i].empty()) continue;
        const auto& path = project.sources[(size_t)required[i]].path;
        int slot = 0;
        const int capacity = (int)std::size(entries);
        while (slot < capacity && entries[slot].key != keys[i]) ++slot;
        if (slot == capacity) {
            slot = 0;
            while (slot < capacity && entries[slot].viewer) ++slot;
            if (!engine || slot == capacity) {
                error = format(msg::cli_too_many_models, {(long long)required.size(), capacity});
                return false;
            }
            auto& e = entries[slot];
            e.key = keys[i];
            e.viewer = std::make_unique<SplatViewer>();
            e.viewer->open(path, kMaxEngineScenes - capacity + slot, engine, 0);
        }
        auto& viewer = *entries[slot].viewer;
        if (viewer.state() == SplatViewer::State::Loading) return false;
        if (!viewer.ready()) { error = format(msg::cli_model_failed, {path, viewer.error()}); return false; }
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
