#pragma once
// The grid Bubble: a view volume as a signed-distance grid, built from any
// calibrated cameras and point set. Viewpoints are rated by how well the
// photos support views from them; cells sightlines end in are solid and stay
// outside; the volume is where good viewpoints dominate, smoothed, about the
// cameras, joined along the photographer's walk. Conservative: separate pieces
// stay apart, as joining them opens doorways, until refine_grid_bubble fits it
// to the trained model.

#include <cstdint>
#include <filesystem>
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
    int cells = 192;           // along the longest side
    double keep = 0.6;         // share of good viewpoints kept
    double smooth = 1.0;       // opening and closing, camera spacings
    double around = 1.5;       // kept about the photos' walk, spacings
    double walk = 4.0;         // longest step of the walk, spacings
    int views = 10000;         // sampled viewpoints, besides the cameras
    int dirs = 64;
    int points = 20000;        // scored points, one per voxel
    int occluders = 300000;    // depth-test and sightline points
    double angle = 30.0;       // degrees from an observer's ray
    int min_obs = 2;
    double surround_gap = 120.0, surround_widest = 75.0;  // degrees
    double far_spread = 8.0;         // background past this times the cameras' spread
    double bad = 0.7;          // a view's support below this is bad
    double good_share = 0.8;   // of a viewpoint's scored views
    int min_pts = 30;
    double seen = 3.0, solid = 0.5;  // sightline counts for a solid cell
    uint64_t seed = 1;
};

struct GridBubble {
    int n[3] = {0, 0, 0};
    double origin[3] = {0, 0, 0};
    double axes[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};  // rows: grid axes
    double cell = 0.0;
    double step = 0.0;       // of the stored distances; 0 before writing
    double up[3] = {0, 0, 1};
    std::vector<float> sdf;  // negative inside, C order
    bool empty() const { return sdf.empty(); }
};

// A parsed dataset's photos in its own frame (the training frame plus its
// centre), and its points there, x, y, z flat.
std::vector<BubbleCamera> bubble_cameras(const ::ParsedDataset& ds);
std::vector<double> bubble_points(const ::ParsedDataset& ds);

// Points are x, y, z flat, in the cameras' frame; `up` need not be unit.
// Empty without two cameras and some points. `log` gets a line per stage.
GridBubble build_grid_bubble(const std::vector<BubbleCamera>& cams,
                             const std::vector<double>& points, const double up[3],
                             const GridBubbleParams& p = {},
                             std::vector<std::string>* log = nullptr);

// After training: depth rendered from the trained splats finds the surfaces.
struct GridRefineParams {
    double free = 2;           // sightlines through a cell to call it free
    double seen = 2, solid = 0.5;  // sightline ends for a solid cell
    double clearance = 1.0;    // kept from solid cells and over the floor, camera spacings
    double grow = 4.0;         // farthest past the first Bubble, camera spacings
    double close = 8.0;        // sightlines this short, camera spacings, ...
    double close_count = 8;    // ... decide a cell alone when this many cross it
    double smooth = 1.0;       // opening and closing, camera spacings
};

// A photo's range to the first surface, w x h pixels over its frame,
// INFINITY where it sees none; same frame and units as its BubbleCamera.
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

// `pre` grown through the space the sightlines (`depths`, one a camera) cross,
// kept off surfaces and the floor, and smoothed. `pre` itself without depths.
GridBubble refine_grid_bubble(const GridBubble& pre, const std::vector<BubbleCamera>& cams,
                              const std::vector<BubbleDepth>& depths, const GridRefineParams& p = {},
                              std::vector<std::string>* log = nullptr);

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
