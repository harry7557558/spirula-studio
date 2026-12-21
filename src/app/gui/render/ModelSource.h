#pragma once

// A loaded model as the render sees it: its kind, renderer settings and the
// frames between its file, its renderer and the project's world. Whoever
// shows it adds its placement and edits (CompareView, `spirula render`).

#include "app/gui/SplatViewer.h"
#include "app/gui/render/FrameRenderer.h"

namespace gui::render {

// Ready `m`'s view, with `norm_to_world` the file's own frame: no placement.
SourceView source_view_of(SplatViewer& m);

}  // namespace gui::render
