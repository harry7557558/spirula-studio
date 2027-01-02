// Keeping a splat model's view inside its dataset's view volume, the grid
// Bubble (data/GridBubble.h): finding it, and the ViewportPanel members.

#include "app/gui/ViewBookmarks.h"
#include "app/gui/ViewportPanel.h"
#include "app/VolumeFit.h"
#include "data/Json.h"
#include "imgui.h"

#include <algorithm>
#include <filesystem>

namespace fs = std::filesystem;
using spirula::Sim3;

namespace gui {

void bind_file_volume(ViewportPanel& panel, const std::string& asked,
                      const std::string& file, const Sim3& file_to_model) {
    const FileHome h = file_home(asked, file);
    std::error_code ec;
    fs::path path;
    // The model's own; the run's, fitted to its model; else its dataset's, which
    // run.json names or the folder holds.
    if (fs::path own = app::own_volume_path(file.empty() ? asked : file); fs::is_regular_file(own, ec))
        path = std::move(own);
    else if (!h.run_dir.empty() && fs::is_regular_file(fs::u8path(h.run_dir) / dsparse::kFittedGridFile, ec))
        path = fs::u8path(h.run_dir) / dsparse::kFittedGridFile;
    else if (!h.run_dir.empty() && fs::is_regular_file(fs::u8path(h.run_dir) / "run.json", ec)) {
        try {
            const JsonValue run = json_parse_file((fs::u8path(h.run_dir) / "run.json").string());
            const JsonValue* named = run.is_object() ? run.find("init_bubble_grid") : nullptr;
            if (named && fs::is_regular_file(fs::u8path(named->as_string()), ec))
                path = fs::u8path(named->as_string());
        } catch (const std::exception&) {
        }
    }
    if (path.empty() && !h.run_dir.empty() && !h.folder.empty())
        path = fs::u8path(h.folder) / dsparse::kInitGridFile;
    std::shared_ptr<const dsparse::GridBubble> grid;
    if (!path.empty() && fs::is_regular_file(path, ec))
        grid = std::make_shared<const dsparse::GridBubble>(dsparse::read_grid_bubble(path));
    panel.set_viewing_volume(std::move(grid), h.file_to_world * file_to_model.inverse());
}

void ViewportPanel::set_viewing_volume(std::shared_ptr<const dsparse::GridBubble> grid,
                                       const Sim3& model_to_volume) {
    _volume = std::move(grid);
    _volume_m2v = model_to_volume;
    _has_inside = false;
    adopt_volume_center();
    keep_in_volume();
}

void ViewportPanel::keep_in_volume() {
    // An orthographic eye stands back by design; it is not a viewpoint.
    if (!_stay_inside || !has_volume() || _ortho || _mode == Mode::Preview) {
        _has_inside = _travel = false;
        return;
    }
    const Sim3 to_volume = _volume_m2v * Sim3::from_3x4(_m2s).inverse();
    const double eye[3] = {_cam.pos[0], _cam.pos[1], _cam.pos[2]};
    double p[3];
    to_volume.apply(eye, p);
    bool shifted = false;
    // Travel is checked along its path; a view set outright is only kept in.
    const bool travel = _travel;
    _travel = false;
    if (_has_inside && travel) {
        shifted = dsparse::brake_in_grid(*_volume, _inside, p, std::min(ImGui::GetIO().DeltaTime, 0.1f));
        shifted = dsparse::sweep_in_grid(*_volume, _inside, p) || shifted;
    } else {
        shifted = dsparse::keep_in_grid(*_volume, p);
    }
    std::copy(p, p + 3, _inside);
    _has_inside = true;
    if (!shifted) return;
    double moved[3];
    to_volume.inverse().apply(p, moved);
    const float pos[3] = {(float)moved[0], (float)moved[1], (float)moved[2]};
    if (_cam.mode == NavCamera::Turntable || _cam.mode == NavCamera::Trackball) {
        // Still facing what it orbits, with the roll it had.
        float up[3];
        _cam.axis_up(up);
        const float tgt[3] = {_cam.target[0], _cam.target[1], _cam.target[2]};
        _cam.look_at(pos, tgt, up);
    } else {
        for (int k = 0; k < 3; k++) {
            _cam.target[k] += pos[k] - _cam.pos[k];
            _cam.pos[k] = pos[k];
        }
    }
    // A glide carries on along the boundary rather than taking this for a hand on the camera.
    if (_glide) _glide_last = _cam;
    _dirty = true;
}

}  // namespace gui
