#pragma once

// A loaded model as the render sees it: its kind, renderer settings and the
// frames between its file, its renderer and the project's world. Whoever
// shows it adds its placement and edits (CompareView, `spirula render`).

#include "app/gui/SplatViewer.h"
#include "app/gui/render/RenderProject.h"
#include <memory>
#include "app/gui/render/FrameRenderer.h"

namespace gui::render {

// Ready `m`'s view, with `norm_to_world` the file's own frame: no placement.
SourceView source_view_of(SplatViewer& m);

// Small libraries stay resident. Larger ones need only the current transition pair.
struct ModelPool {
    struct Entry {
        std::string key;
        std::unique_ptr<SplatViewer> viewer;
    } entries[4];
    std::mutex* engine = nullptr;
    std::vector<SourceView> base;
    std::vector<int> mapping;
    bool waiting = false;
    bool prepare(const RenderProject& project, double time, FrameRenderer& renderer,
                 const std::vector<int>& attached, std::string& error);
    bool focus(const RenderProject& project, const Trajectory& tr, FrameRenderer& renderer,
               const std::vector<int>& attached, FocusTrack& track, std::string& error);
    void clear(FrameRenderer& renderer);
};

std::string library_error(const RenderProject& project);

}  // namespace gui::render
