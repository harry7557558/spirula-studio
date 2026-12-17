// The cameras a tracker follows: one lens, or the lenses of a rig, each with
// the intrinsics of the grey frames it is handed and its place on the body.
// Built from a file's factory calibration where it has one, guessed otherwise
// (sfm/slam/Tracker.h refines a guessed focal as it goes).
#pragma once

#include <cmath>
#include <cstdint>
#include <vector>

#include "sfm/core/Camera.h"
#include "sfm/core/LensCalibration.h"
#include "sfm/core/Telemetry.h"
#include "sfm/slam/Klt.h"

namespace sfm::slam {

struct TrackLens {
    Camera cam;                    // in grey-frame pixels
    Mat3 R = mat3Identity();       // rig <- camera
    Vec3 t{0, 0, 0};               // the lens's centre in the rig, metres
    std::vector<uint8_t> mask;     // width*height, nonzero where a feature may sit
    std::vector<uint8_t> drawn;    // ... 0 where a person drew no scene, kept through every rebuild; empty = none
    bool calibrated = false;       // the intrinsics came with the file
    // A person gave them: nothing is searched for, and `exact` ones are not
    // refined either.
    bool stated = false, exact = false;
    bool fisheye = false;          // said to be a fisheye: only those shapes are searched
    double half_fov = 0;           // radians from the axis the picture is read to

    Vec3 bearing(const Pt& p) const { return mul(R, cam.bearing({(double)p.x, (double)p.y})); }
    // False for a direction behind a rectilinear lens or outside the frame.
    bool project(const Vec3& rig_dir, Pt& p) const {
        const Vec3 d = mul(transpose(R), rig_dir);
        if (!cam.wideFov() && d.z < 0.05 * d.norm()) return false;
        const Vec2 q = cam.project(d);
        p = {(float)q.x, (float)q.y};
        return q.x >= 0 && q.y >= 0 && q.x <= cam.width - 1 && q.y <= cam.height - 1;
    }
};

struct TrackRig {
    std::vector<TrackLens> lens;
    bool full_sphere = false;      // turning the body loses no view
    double readout = 0;            // rolling-shutter readout, seconds; 0 unknown

    // Radians one grey pixel subtends at the middle of the first lens.
    double pixelAngle() const { return lens.empty() ? 0.005 : 1.0 / lens[0].cam.focal(); }
};

// A camera calibrated at `from` pixels, as it reads a frame box-filtered down
// to `to`: pixel centres sit at integers, so the centre moves by half a pixel.
inline Camera scaledCamera(Camera c, int to_w, int to_h) {
    const double sx = (double)to_w / c.width, sy = (double)to_h / c.height;
    c.fx *= sx;
    c.fy *= sy;
    c.cx = (c.cx + 0.5) * sx - 0.5;
    c.cy = (c.cy + 0.5) * sy - 0.5;
    c.width = to_w;
    c.height = to_h;
    return c;
}

// Usable where the ray is within `half_fov` of the axis and `margin` pixels
// inside the frame.
inline void buildLensMask(TrackLens& l, int margin = 6) {
    const int w = l.cam.width, h = l.cam.height;
    l.mask.assign((size_t)w * h, 0);
    const double cos_lim = l.half_fov > 0 ? std::cos(l.half_fov) : -2.0;
    for (int y = margin; y < h - margin; y++)
        for (int x = margin; x < w - margin; x++) {
            if (cos_lim > -1.5) {
                const Vec3 b = l.cam.bearing({(double)x, (double)y});
                if (!(b.z >= cos_lim)) continue;
                // The inversion wraps past the model's own limit: keep what round-trips.
                const Vec2 q = l.cam.project(b);
                if (std::fabs(q.x - x) > 0.5 || std::fabs(q.y - y) > 0.5) continue;
            }
            l.mask[(size_t)y * w + x] = 1;
        }
    if (l.drawn.size() == l.mask.size())
        for (size_t k = 0; k < l.mask.size(); k++)
            if (!l.drawn[k]) l.mask[k] = 0;
}

// Takes the camera's own body out of where features may sit: `outline` is x y
// pairs at `w` x `h` (the calibration's frame), drawn onto the grey frame.
inline void carveOutline(TrackLens& l, const std::vector<double>& outline, int w, int h) {
    const size_t n = outline.size() / 2;
    if (n < 3 || w <= 0 || h <= 0) return;
    const double sx = (double)w / l.cam.width, sy = (double)h / l.cam.height;
    for (int y = 0; y < l.cam.height; y++)
        for (int x = 0; x < l.cam.width; x++) {
            uint8_t& m = l.mask[(size_t)y * l.cam.width + x];
            if (!m) continue;
            const double px = (x + 0.5) * sx - 0.5, py = (y + 0.5) * sy - 0.5;
            bool in = false;
            for (size_t i = 0, j = n - 1; i < n; j = i++) {
                const double xi = outline[2 * i], yi = outline[2 * i + 1];
                const double xj = outline[2 * j], yj = outline[2 * j + 1];
                if ((yi > py) != (yj > py) && px < (xj - xi) * (py - yi) / (yj - yi) + xi) in = !in;
            }
            if (in) m = 0;
        }
}

// The rig a file's factory calibration describes, at the grey size given per
// track. Empty when a lens does not fit the fisheye model.
inline TrackRig rigFromCalibration(const std::vector<LensCalibration>& lenses,
                                   const std::vector<std::pair<int, int>>& grey) {
    TrackRig rig;
    for (size_t i = 0; i < lenses.size() && i < grey.size(); i++) {
        const LensCalibration& lc = lenses[i];
        LensFit fit;
        if (lc.mirror || !lensParams(lc, CamModel::ThinPrismFisheye, fit)) return TrackRig();
        TrackLens l;
        l.cam.model = CamModel::ThinPrismFisheye;
        l.cam.width = lc.width;
        l.cam.height = lc.height;
        unpackColmap(l.cam, fit.params.data());
        l.cam = scaledCamera(l.cam, grey[i].first, grey[i].second);
        l.calibrated = true;
        l.half_fov = fit.theta_max * 0.98;
        if (lc.has_pose) {
            for (int k = 0; k < 9; k++) l.R[(size_t)k] = lc.rig_from_cam[k];
            l.t = {lc.rig_from_cam_t[0], lc.rig_from_cam_t[1], lc.rig_from_cam_t[2]};
        } else if (i == 1) {
            // Back-to-back lenses: a half turn about the picture's vertical.
            l.R = {-1, 0, 0, 0, 1, 0, 0, 0, -1};
        }
        buildLensMask(l);
        carveOutline(l, lc.occlusion, lc.width, lc.height);
        rig.lens.push_back(std::move(l));
    }
    rig.full_sphere = rig.lens.size() >= 2;
    return rig;
}

// Lenses nothing is known about, or only a `focal` (grey-frame pixels): two
// square tracks are a 360 camera's back-to-back fisheyes, a little over 180
// degrees each; anything else a rectilinear lens at a phone's usual field.
inline TrackRig rigGuessed(const std::vector<std::pair<int, int>>& grey, double focal = 0) {
    TrackRig rig;
    const bool dual = grey.size() == 2 && grey[0].first == grey[0].second &&
                      grey[0] == grey[1];
    for (size_t i = 0; i < grey.size() && (dual || i == 0); i++) {
        const int w = grey[i].first, h = grey[i].second;
        TrackLens l;
        if (dual) {
            // 190 degrees across the image circle: every maker's is within a few
            // of it, and a stated focal is believed where it says 170 to 230.
            double half = 95.0 * M_PI / 180.0;
            if (focal > 0 && 0.5 * w / focal > 85.0 * M_PI / 180.0 &&
                0.5 * w / focal < 115.0 * M_PI / 180.0)
                half = 0.5 * w / focal;
            l.cam = Camera::defaultFor(0, w, h, 0.5 * w / half, CamModel::OpenCVFisheye);
            l.half_fov = std::min(half - 2.0 * M_PI / 180.0, 93.0 * M_PI / 180.0);
            if (i == 1) l.R = {-1, 0, 0, 0, 1, 0, 0, 0, -1};
        } else {
            // 68 degrees across the long side.
            l.cam = Camera::defaultFor(0, w, h, 0.74 * std::max(w, h), CamModel::SimplePinhole);
        }
        buildLensMask(l);
        rig.lens.push_back(std::move(l));
    }
    rig.full_sphere = dual;
    return rig;
}

}  // namespace sfm::slam
