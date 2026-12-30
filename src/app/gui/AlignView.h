#pragma once

// AlignView -- the reconstruction being placed in the LiDAR scan, step by
// step (app/AlignLive.h): the scan's points dimmed, the cameras' points over
// them coloured by how far they are from its surface, and a curve of that
// distance to walk along. Steps come faster than they can be watched, so the
// view plays them at a pace of its own, during the run and after it.

#include "app/AlignLive.h"
#include "app/gui/ViewportPanel.h"
#include "data/DatasetParser.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace gui {

class AlignView : private ViewportInteractor {
public:
    // What the run's worker hands the alignment to (RunFilms::align).
    app::AlignLive& live() { return _live; }

    // ---- the GUI thread ----
    void clear();
    bool any();
    // The run is still placing, or its steps are still being played.
    bool placing();
    // Steps are being played now, so frames must keep coming.
    bool animating() const { return _playing; }
    void draw(float height);
    void destroy_gl();

private:
    // Where a body is at one step, and which step last measured it.
    struct Place {
        bool shown = false;
        sfm::Sim3 pose;
        int measured = -1;
    };
    struct Extent {
        double centre[3] = {0, 0, 0};   // in the body's own frame
        double radius = 1.0;
    };

    void sync();
    size_t last() const { return _v.steps.size() - 1; }
    size_t shown() const;
    void play();
    std::vector<Place> places(size_t step) const;
    void rebuild(size_t step);
    void follow(size_t step);
    void draw_status(size_t step);
    void draw_timeline(size_t step);
    void draw_legend(const ViewportOverlay& v, const app::AlignStep& s) const;

    // ViewportInteractor: nothing is edited, marks are drawn over the points.
    bool owns_left_button() const override { return false; }
    bool on_viewport_input(const ViewportInput&) override { return false; }
    void draw_viewport_overlay(const ViewportOverlay& v) override;

    app::AlignLive _live;
    app::AlignLive::View _v;
    std::vector<Extent> _extent;    // per body
    double _origin[3] = {0, 0, 0};  // of the frame drawn in, in the first scan's

    // The step shown, a fraction on while playing; to the newest while `_latest`.
    double _at = 0.0;
    double _ticked = -1.0;
    bool _latest = true, _playing = false;

    bool _show_scan = true, _show_points = true, _show_cameras = true, _by_distance = true;
    bool _follow = true;            // the view keeps to what is being placed

    ViewportPanel _view;
    ParsedDataset _ds;
    PostSplitCameras _post;
    std::vector<Place> _places;     // at the step built
    // What the points on screen were built from.
    int64_t _built_step = -1;
    int _built_look = -1;
    int64_t _framed = -1;           // what the view was last framed on
    size_t _over = 0;               // the step the overlay draws
};

}  // namespace gui
