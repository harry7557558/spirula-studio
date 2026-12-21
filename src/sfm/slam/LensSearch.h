// Which lens a video was shot through, from its feature tracks alone.
//
// Two views cannot say: each point's depth absorbs a wrong focal, and every
// lens tried explained 98 % of a pair's tracks. Several views can. A handful
// of frames with motion between them are reconstructed under each of a
// spread of lenses -- rectilinear through stereographic to equidistant, 50
// to 170 degrees across -- and the lens that leaves the least reprojection
// error wins. Where the camera only turned, nothing triangulates and the
// frames are fitted as rotations of one sphere instead, which is sharper
// still: a pan's flow grows towards the edge of the frame by the lens's own
// law. The winner's focal is then refined on the same frames.
#pragma once

#include <cstdint>
#include <unordered_map>
#include <vector>

#include "sfm/core/Camera.h"
#include "sfm/slam/Klt.h"

namespace sfm::slam {

// The rotation taking most of `a` onto `b`, unit vectors both: two-pair
// samples, then a least-squares refit on what agreed within `thr` radians.
// Returns the count that agreed and marks them in `mask`.
int fitRotation(const std::vector<Vec3>& a, const std::vector<Vec3>& b, double thr, unsigned seed,
                Mat3& R, std::vector<char>& mask);

struct LensResult {
    bool found = false;
    Camera camera;
    double half_fov = 0;     // radians read from the axis; 0 = the whole frame
    bool rotation = false;   // judged on frames that only turned
    double error_px = 0;     // median reprojection error it left
    double margin = 0;       // the runner-up's error over the winner's
};

class LensSearch {
public:
    LensSearch(int width, int height, double max_error_px, bool fisheye_only = false);

    // One frame's live tracks, by a number that names the track for as long
    // as it lives. True once enough has been seen to decide.
    bool push(const std::vector<std::pair<int64_t, Pt>>& tracks);
    LensResult result() const { return result_; }

private:
    struct Candidate {
        Camera cam;
        double half_fov = 0;
    };
    struct Score {
        double rot_fraction = 0;   // tracks a pure rotation explains, mean over the frames
        double rot_error = 1e9;    // ... and their median error, pixels
        double rot_scale = 1;      // ... at this multiple of the candidate's focal
        double fit_fraction = 0;   // observations a reconstruction explains
        double fit_error = 1e9;    // pixels at the refined focal
        double focal_scale = 1;    // the reconstruction's refined focal over the candidate's
    };
    Score evaluate(const Candidate& c) const;
    void decide();

    int width_, height_;
    double max_error_px_;
    std::vector<Candidate> candidates_;
    std::vector<std::unordered_map<int64_t, Pt>> frames_;   // the kept ones
    LensResult result_;
};

}  // namespace sfm::slam
