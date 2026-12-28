#pragma once

// Depth and normal maps of a camera, rendered from a laser scan's points: the
// front-most point per pixel, then the far points that showed through gaps in
// a nearer surface removed and pinholes filled. Normals are taken from that
// depth with the engine's own stencil (shaders/pixel_wise.slang
// points_to_normal), so they mean what the trainer's depth normals mean.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace scandepth { class ScanDepthGpu; }

namespace app {

// What the filters go by, on the host and on the device.
namespace maprule {
// A far point seen through a gap in a nearer surface is further than its
// window's nearest by more than this; a floor at grazing incidence 30 m out
// changes by ~3% across the window of a 1600 px map.
inline constexpr float kBleedRatio = 1.05f;
inline constexpr float kBleedSlack = 0.01f;   // metres
// A hole is filled only from neighbours on one surface, and from four or more
// of the eight: a straight edge has three, so a silhouette does not creep into
// the sky behind it. Four passes close what a sparse surface leaves.
inline constexpr float kFillSpread = 1.05f;
inline constexpr int kFillNeighbours = 4;
inline constexpr int kFillPasses = 4;
// A normal is taken only where its stencil stays on one surface.
inline constexpr float kNormalSpread = 0.1f;
// A point's footprint, in pixels either side, is at most this: past it a
// silhouette grows into the background by more than it hides.
inline constexpr int kMaxFootprint = 3;
}  // namespace maprule

// Points as float offsets from `origin`, sorted into cubic cells so a pinhole
// camera projects only the cells in front of it.
struct ScanCloud {
    struct Cell {
        uint32_t begin = 0, end = 0;
        float center[3] = {0, 0, 0};
        float radius = 0;
        float spacing = 0;   // between neighbouring points, as if on one surface
    };
    double origin[3] = {0, 0, 0};
    std::vector<float> xyz;      // [N*3]
    std::vector<uint8_t> rgb;    // [N*3]
    std::vector<Cell> cells;
    size_t size() const { return xyz.size() / 3; }
};

ScanCloud build_scan_cloud(const std::vector<double>& xyz, const std::vector<uint8_t>& rgb,
                           double cell_edge);

// A camera at the map's own resolution: OpenCV-axis camera-to-world, row-major
// 3x4, pixel centres at +0.5, `model` a CameraModelType and `tier` the
// CameraDistortionType `dist` is in.
struct MapCamera {
    int model = 0;
    int tier = 0;
    float dist[8] = {};
    double c2w[12] = {};
    double fx = 0, fy = 0, cx = 0, cy = 0;
    int width = 0, height = 0;
};

// What every view through one camera shares: its unit ray per pixel (zero
// where it has none), and how far off the axis a point in the frame can be.
struct MapLens {
    MapCamera cam;
    std::vector<float> rays;                    // [height * width * 3]
    double reach = 3.14159265358979323846;      // radians; pi culls nothing
};
// Without its rays, which are most of the work, only `reach` is set.
MapLens make_map_lens(const MapCamera& cam, bool with_rays = true);
// A point of the camera's frame to its pixel; false outside the map.
bool map_pixel(const MapLens& lens, const double p[3], double px[2]);

// World to camera as p = R q + b, for q of ScanCloud::xyz.
struct MapPose {
    double R[9] = {}, b[3] = {};
};
// A cell the camera may see, drawn from every `stride`-th of its points.
struct CellDraw {
    uint32_t begin = 0, end = 0, stride = 1;
    float spacing = 0, away = 0;
};
std::vector<CellDraw> visible_cells(const ScanCloud& cloud, const MapCamera& cam, double reach,
                                    MapPose& pose);

// Half the width of the normals' stencil and of the show-through filter.
inline int map_stencil(int width, int height) {
    return std::max(1, (int)std::lround(std::max(width, height) / 800.0));
}

// The front-most point per pixel: its index (UINT32_MAX where none) and its
// distance (along the ray when `ray_depth`, else the optical axis). Points
// cover their share of the surface, so a sparse one still hides what is behind.
void render_front(const ScanCloud& cloud, const MapCamera& cam, bool ray_depth,
                  std::vector<uint32_t>& index, std::vector<float>& depth);

// What the scan looks like from `cam`: its colours, front-most first, with the
// gaps a sparse surface leaves filled from neighbours on that surface; black
// where it has nothing.
void render_color(const ScanCloud& cloud, const MapCamera& cam, std::vector<uint8_t>& rgb);

// Metres, 0 where the scan says nothing; unit normals in the camera's frame,
// facing it, all zero where none.
void render_depth_normal(const ScanCloud& cloud, const MapCamera& cam, bool ray_depth,
                         std::vector<float>& depth, std::vector<float>& normal);
// The same with `cam`'s lens at hand, which is most of the filters' cost.
void render_depth_normal(const ScanCloud& cloud, const MapCamera& cam, const MapLens& lens, bool ray_depth,
                         std::vector<float>& depth, std::vector<float>& normal);

// render_depth_normal for many views of one scan: on the inference layer's
// device (scandepth/ScanDepthGpu.h) where the build has one and the scan fits
// its free memory, else on the calling thread. SS_SCAN_CPU=1 forces the host.
class MapRenderer {
public:
    // `cloud` must outlive it; no map may have more than `max_pixels`.
    MapRenderer(const ScanCloud& cloud, size_t max_pixels);
    ~MapRenderer();
    // Any thread. Normals as RGB8, 127.5 + 127.5 n, all 0 where none.
    void render(const MapCamera& cam, bool ray_depth, std::vector<float>& depth,
                std::vector<uint8_t>& normal);
    // `cam`'s lens as render() uses it, without its rays unless asked.
    std::shared_ptr<const MapLens> lens(const MapCamera& cam, bool with_rays = false);
    std::string device() const;                          // its name, "" on the host
    // Why not a device; "" on one, or in a build that has none.
    const std::string& why_host() const { return _why_host; }

private:
    const ScanCloud& _cloud;
    std::unique_ptr<scandepth::ScanDepthGpu> _gpu;
    std::string _why_host;
    std::mutex _mu;
    std::vector<std::shared_ptr<const MapLens>> _lenses;   // latest used first
};

}  // namespace app
