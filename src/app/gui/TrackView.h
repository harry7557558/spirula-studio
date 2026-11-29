#pragma once

// TrackView -- the camera-tracking pass of each video, drawn as it runs.
//
// The pass fills an app::TrackLive from its own thread; this reads what is new
// every frame it is drawn and paints the path and the map with the window's
// draw list, so a pose is on screen the frame after it was found. A picture
// of the video sits in a corner, and a slider walks the path and the picture
// together, during the pass and after it.

#include "app/TrackLive.h"
#include "app/gui/PreviewTexture.h"

#include <imgui.h>

#include <memory>
#include <vector>

namespace gui {

class TrackViews {
public:
    // What the run's worker hands its passes to (RunFilms::tracks).
    app::TrackLiveSet& set() { return _set; }

    // ---- the GUI thread ----
    void clear();
    bool any() const { return !_set.empty(); }
    // Some pass has started and not finished.
    bool running();
    void draw(float height);
    void destroy_gl() { _tex.reset(); }

private:
    struct V3 {
        float x = 0, y = 0, z = 0;
    };
    struct Shown {
        std::shared_ptr<app::TrackLiveSet::Pass> pass;
        app::TrackLive::View view;
    };

    void sync();
    int pick();
    void draw_options();
    void draw_picture(Shown& p, const ImVec2& at, const ImVec2& size);
    void paint(const Shown& p, const ImVec2& at, const ImVec2& size, int64_t frame);

    app::TrackLiveSet _set;
    std::vector<Shown> _shown;
    const void* _picked = nullptr;   // the pass asked for; null follows the one running

    // Options.
    bool _options_open = false;
    bool _show_path = true, _show_points = true, _show_active = true, _show_kept = true;
    bool _show_camera = true, _show_picture = true;
    float _point_px = 1.5f, _picture_share = 0.3f;

    // A turntable about `_target`, in a frame whose +Z is up.
    float _yaw = 0.7f, _pitch = 0.6f, _dist = 5.0f;
    V3 _target;
    bool _follow = true;       // the target and the distance keep to the camera
    bool _zoomed = false;      // ... except the distance, which the wheel set

    // The frame the slider stands at; following the latest while `_live`.
    bool _live = true;
    int64_t _frame = -1;
    PreviewTexture _tex;
    int64_t _tex_frame = -1;
    const void* _tex_pass = nullptr;
};

}  // namespace gui
