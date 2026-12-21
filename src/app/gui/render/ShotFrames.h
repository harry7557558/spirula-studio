#pragma once

// What one moment of a RenderProject asks the FrameRenderer for: the camera,
// which shots are on screen and how far through their transitions, each
// model's look, and the fades. Shared by the render mode and `spirula render`.

#include "app/gui/render/FrameRenderer.h"
#include "app/gui/render/RenderProject.h"
#include "app/gui/render/Trajectory.h"

#include <vector>

namespace gui::render {

// `rt[i]`: the renderer's layer showing project source i, -1 when none. `fr`
// is asked where the models are, for the 3D transitions.
FrameSpec frame_spec(const RenderProject& p, const Trajectory& tr, FrameRenderer& fr,
                     const std::vector<int>& rt, double t, int W, int H, bool photo);

}  // namespace gui::render
