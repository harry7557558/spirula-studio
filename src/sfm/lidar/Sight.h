// The cameras that ride with a LiDAR. Corners are followed from frame to frame
// (sfm/slam/Klt.h); each is given its place where its ray meets the surface
// the LiDAR mapped, and every later sight of it is a residual of the sweep's
// own pose, fitted with the LiDAR's returns (Odometry.h's Rider). Over a
// stretch already followed the same sightings say where the camera sits and
// what its lens is (EyeFit.h). docs/notes/lidar-slam.md.
#pragma once

#include <cstdint>
#include <vector>

#include "sfm/lidar/Odometry.h"
#include "sfm/slam/TrackRig.h"

namespace sfm::lidar {

struct Eye {
    // Its camera in the grey frame's pixels and where a corner may sit; R and
    // t place it on the LiDAR: x_lidar = R x_camera + t.
    slam::TrackLens lens;
    double lag = 0;              // seconds added to a frame's stamp to read the LiDAR's clock
};

struct SightOptions {
    int corners = 260;           // followed per camera
    int cell = 20;               // grey pixels: one corner a cell
    double pixel_sigma = 1.5;    // grey pixels, a corner seen again
    double surface_sigma = 0.03; // metres, of where its ray met the map
    double reach = 80.0;         // metres a ray is followed
    int patience = 6;            // frames a corner waits for the map to reach it
    bool log = false;            // sightings are kept (EyeFit.h),
    int log_every = 1;           // ... of every so many frames of a camera
};

// A frame as it was seen.
struct Glance {
    int eye = 0;
    int64_t index = 0;           // the source's frame
    double t = 0;                // on the LiDAR's clock
    int followed = 0, placed = 0;   // corners held from the frame before, and of them on the map
    float flow = -1;             // their median shift since then, grey pixels
    float depth = 0, near_depth = 0;   // the placed ones' median distance and lower quartile
};

struct Sighting {
    uint32_t corner = 0;
    int eye = 0;
    double t = 0;                // on the LiDAR's clock, as its camera's lag stood
    float x = 0, y = 0;
};

// Where a corner's ray met the map: the plane n . x + d = 0 there.
struct Placement {
    uint32_t corner = 0;
    int eye = 0;
    double t = 0;
    float x = 0, y = 0;
    float n[3] = {0, 0, 0}, d = 0;
};

// Where the ray from `o` along unit `dir` first meets the map: stepped by the
// distance to the nearest point, then the plane through the points there.
bool castRay(const OdometryMap& map, const Spacing& spacing, const Vec3& o, const Vec3& dir, double reach,
             Vec3& X, float n[3], float& d);

class Sight : public Rider {
public:
    explicit Sight(std::vector<Eye> eyes, const SightOptions& opt = {});

    // A frame of camera `eye`, stamped on its own clock: each camera's in
    // time order, and before the sweep that covers them is added.
    void push(int eye, int64_t index, double stamp, const uint8_t* grey);

    void observe(const Track& track, int k) override;
    int rows(const Mat3& R, const Vec3& p, double* H, double* g) override;
    void settle(const Track& track, int k, const OdometryMap& map, const Spacing& spacing) override;

    // Over a track already followed: every frame pushed, seen from where the
    // track ended up and placed on its whole map.
    void survey(const Track& track, const OdometryMap& map, const Spacing& spacing);
    // The frames to come do not follow the last ones: every corner is let go.
    void cut();

    const std::vector<Eye>& eyes() const { return eyes_; }
    const std::vector<Glance>& glances() const { return glances_; }
    const std::vector<Sighting>& sightings() const { return sightings_; }
    const std::vector<Placement>& placements() const { return placements_; }
    // Residuals handed to fits so far, and those the fits left standing out.
    int64_t rowsUsed() const { return rows_used_; }
    int64_t rowsOff() const { return rows_off_; }

private:
    struct Corner {
        slam::Pt at;
        uint32_t id = 0;
        bool placed = false;
        Vec3 X;
        int waited = 0, off = 0;
    };
    struct Frame {
        int eye = 0;
        int64_t index = 0;
        double t = 0;
        slam::Pyramid pyramid;
    };
    struct State {
        slam::Pyramid last;
        bool any = false, fresh = false;
        int64_t frames = 0;
        Mat3 R_last = mat3Identity();   // the camera in the world at the frame its corners stand in
        double t_last = 0;
        std::vector<Corner> corners;
    };
    struct Row {
        int eye = 0;
        uint32_t corner = 0;
        Vec3 X, b, e1, e2;
        Mat3 M = mat3Identity();        // the camera's axes from the LiDAR's at the sweep's end
        Vec3 c;                         // ... and its centre there
        double focal = 1;
    };

    void see(Frame& f, const Mat3& R, const Vec3& p);
    void place(int eye, const Mat3& R, const Vec3& p, const OdometryMap& map, const Spacing& spacing);
    bool residual(const Row& r, const Mat3& R, const Vec3& p, double out[2], double& sigma, Vec3* u, double* s) const;

    std::vector<Eye> eyes_;
    SightOptions opt_;
    std::vector<State> state_;
    std::vector<Frame> pending_;
    std::vector<Row> rows_;
    std::vector<Glance> glances_;
    std::vector<Sighting> sightings_;
    std::vector<Placement> placements_;
    uint32_t next_id_ = 1;
    int64_t rows_used_ = 0, rows_off_ = 0;
};

}  // namespace sfm::lidar
