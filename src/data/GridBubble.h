#pragma once
// The grid Bubble: a view volume as a signed-distance grid, from any calibrated
// cameras. The start is where enough photos look, near level and from all round, as
// if the space were empty, down to the ground; refine_grid_bubble then fits it to
// the trained model. docs/notes/viewer-navigation.md.

#include "data/BubbleFit.h"

#include <array>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <vector>

struct ParsedDataset;

namespace dsparse {

// One photo: centre, world-to-camera rotation (rows: right, down, forward),
// intrinsics and model (core/CameraModel.h CameraModelType as int).
struct BubbleCamera {
    double c[3];
    double r[9];
    double fx, fy, cx, cy;
    int width, height, model;
};

struct GridBubbleParams {
    int cells = 192;          // about, along the longest side
    double level = 20.0;      // degrees off level at which a sightline stops counting
    double saturate = 0.1;    // of the photos' median view density: a direction half counts
    double photos = 0.05;     // share of the photos rated under the cutoff
    bool ground = true;       // floored at the ground found under the photos
};

struct GridBubble {
    int n[3] = {0, 0, 0};
    double origin[3] = {0, 0, 0};
    double axes[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};  // rows: grid axes
    double cell = 0.0;
    double step = 0.0;       // of the stored distances; 0 before writing
    double up[3] = {0, 0, 1};
    std::optional<bool> ground;  // whether one was looked for; not in older or hand-made files
    std::vector<float> sdf;  // negative inside, C order
    bool empty() const { return sdf.empty(); }
};

// A parsed dataset's photos in its own frame (the training frame plus its
// centre), and its points there, x, y, z flat.
std::vector<BubbleCamera> bubble_cameras(const ::ParsedDataset& ds);
std::vector<double> bubble_points(const ::ParsedDataset& ds);
// Its up there: the levelling is in the file's axes, the photos in the raw ones.
std::array<double, 3> bubble_up(const ::ParsedDataset& ds);

// Points are x, y, z flat, in the cameras' frame, for the ground only; `up` need not
// be unit. Empty without two cameras. `log` gets a line per stage.
GridBubble build_grid_bubble(const std::vector<BubbleCamera>& cams,
                             const std::vector<double>& points, const double up[3],
                             const GridBubbleParams& p = {},
                             std::vector<std::string>* log = nullptr);

// After training the Bubble stops at dense surfaces, walls, poles and the ground, or in
// empty space where the start does (data/BubbleFit.h).
struct GridRefineParams {
    double seen = 2, solid = 0.5;  // sightlines a cell needs, and the share ending in a dense one
    double close = 8.0;        // sightlines this short, camera spacings, ...
    double close_count = 8;    // ... decide a cell alone when this many cross it
    double spray = 0.12;       // dense, but with less of it than this in splats over half opaque
    bool ground = true;
    SceneKind kind = SceneKind::Auto;
};

// A trained splat: its place, the area that stops light, its longest radius and opacity.
struct BubbleSplat {
    double x[3];
    double area, size, opacity;
};

// A photo's range to the first surface, w x h pixels over its frame,
// INFINITY where it sees none, 0 where unknown; same frame and units as its BubbleCamera.
struct BubbleDepth {
    int w = 0, h = 0;
    std::vector<float> range;
};

// The nearest of `pts` (x, y, z flat) per pixel, long_side across: a stand-in
// for a rendered depth, for tests.
BubbleDepth points_depth(const BubbleCamera& c, const std::vector<double>& pts, int long_side = 128);

// The share of pixels where two depths of one view, both seen, are within a tenth
// of each other, over all views; -1 with too few to tell. Low when a model has
// moved from the frame of the points `b` comes from.
double depth_agreement(const std::vector<BubbleDepth>& a, const std::vector<BubbleDepth>& b);

// `pre` fitted to the sightlines (`depths`, one a camera), the dataset's points and the
// model's splats, all in the cameras' frame. `pre` itself without depths. `start` gets
// what it was fitted from: `pre` cut at the walls, about every photo.
GridBubble refine_grid_bubble(const GridBubble& pre, const std::vector<BubbleCamera>& cams,
                              const std::vector<BubbleDepth>& depths, const std::vector<double>& points,
                              const std::vector<BubbleSplat>& splats, const GridRefineParams& p = {},
                              std::vector<std::string>* log = nullptr, GridBubble* start = nullptr);

// Beside the dataset, as built before training, and in a run's folder, fitted to
// its model.
inline constexpr const char* kInitGridFile = "init_bubble_grid.bin";
inline constexpr const char* kFittedGridFile = "bubble_grid.bin";
// Either file: a line of JSON, then a signed byte a cell of cell / 16.
std::string grid_bubble_bin(const GridBubble& g);
bool write_grid_bubble(const std::filesystem::path& path, const GridBubble& g);
// Empty when the file is missing or not one.
GridBubble read_grid_bubble(const std::filesystem::path& path);

// Signed distance at x (the grid's frame), trilinear; past the grid, plus the gap.
double grid_distance(const GridBubble& g, const double x[3]);
// An x outside goes down the distance's gradient onto the boundary; true if moved.
bool keep_in_grid(const GridBubble& g, double x[3]);
// A move from inside to x, checked every half cell: stopped where it first leaves and
// slid along the boundary there, so nothing thin is passed. For travel, not jumps.
bool sweep_in_grid(const GridBubble& g, const double from[3], double x[3]);
// A move from inside to x, taking dt seconds, that heads for the boundary within 0.4 s
// loses part of its approach, more the nearer it is: it slows gradually, sideways kept.
bool brake_in_grid(const GridBubble& g, const double from[3], double x[3], double dt);
// The inside's centroid; false when there is none.
bool grid_center(const GridBubble& g, double c[3]);

}  // namespace dsparse
