#pragma once

// TrackView -- the camera-tracking pass of each video, drawn as it runs.
//
// The pass fills an app::TrackLive from its own thread; this reads what is
// new and shows the map through a ViewportPanel -- the model view's camera,
// gizmo and Options -- with the path, the kept frames and the camera drawn
// over it. A picture of the video sits in a corner, and a slider walks the
// path and the picture together, during the pass and after it.

#include "app/TrackLive.h"
#include "app/gui/PreviewTexture.h"
#include "app/gui/ViewportPanel.h"
#include "data/DatasetParser.h"

#include <imgui.h>

#include <future>
#include <memory>
#include <vector>

namespace gui {

class TrackViews : private ViewportInteractor {
public:
    // What the run's worker hands its passes to (RunFilms::tracks).
    app::TrackLiveSet& set() { return _set; }

    // ---- the GUI thread ----
    void clear();
    bool any() const { return !_set.empty(); }
    // Some pass is reading frames now: one waiting its turn is not running.
    bool running();
    // Every pass listed is a LiDAR's sweeps followed alone: no camera's.
    bool lidar_alone();
    void draw(float height);
    void destroy_gl();

private:
    struct V3 {
        float x = 0, y = 0, z = 0;
    };
    struct Shown {
        std::shared_ptr<app::TrackLiveSet::Pass> pass;
        app::TrackLive::View view;
    };
    // Where each chunk is drawn: in place where the tracker set it down
    // (images alone), else each in a frame of its own, side by side.
    struct Layout {
        std::vector<V3> origin;
        std::vector<float> reach;
        float extent = 0.0f;    // half the longest side of the box all the paths fill
        size_t last = 0;        // the newest chunk with a path; chunks.size() for none
    };

    void sync();
    int pick();
    void draw_layers();
    void draw_picture(const Shown& p, ImDrawList* dl, const ImVec2& at, const ImVec2& size);
    void read_files(const app::TrackLivePicture& pic);
    Layout lay_out(const Shown& p) const;
    V3 world(const Shown& p, const Layout& l, size_t k, const float* q) const;
    void rebuild(const Shown& p, const Layout& l);
    void follow(const Shown& p, const Layout& l, int64_t frame);

    // ViewportInteractor: nothing is edited, the path is drawn over the map.
    bool owns_left_button() const override { return false; }
    bool on_viewport_input(const ViewportInput&) override { return false; }
    void draw_viewport_overlay(const ViewportOverlay& v) override;

    app::TrackLiveSet _set;
    std::vector<Shown> _shown;
    const void* _picked = nullptr;   // the pass asked for; null follows the one running

    // What is drawn over the map.
    bool _show_path = true, _show_active = true, _show_kept = true;
    bool _show_camera = true, _show_picture = true;
    float _picture_share = 0.3f;

    // The map, as the panel takes it, and what it was built from.
    ViewportPanel _view;
    ParsedDataset _ds;
    PostSplitCameras _post;
    const void* _built_pass = nullptr;
    uint64_t _built_serial = 0;
    double _built_at = -1.0;
    bool _follow = true;       // the view keeps to the camera
    const Shown* _over = nullptr;   // what the overlay draws this frame
    int64_t _over_frame = -1;
    bool _over_picture = false;

    // The frame the slider stands at; following the latest while `_live`.
    bool _live = true;
    int64_t _frame = -1;
    PreviewTexture _tex;
    int64_t _tex_frame = -1;
    const void* _tex_pass = nullptr;
    // A picture being read from files, and which one of which pass.
    std::future<Picture> _file_read;
    int64_t _file_frame = -1;
    const void* _file_pass = nullptr;
};

}  // namespace gui
