#pragma once

// A distorted camera into a monocular geometry model and back: the frame is
// resampled into pinhole faces on the way in and the prediction gathered into
// the source camera's own frame on the way out, planned once per camera.
//
// The faces are laid out from what the lens actually holds -- a front face
// plus a ring of upright square faces reaching the visible boundary -- and
// OVERLAP so `gather` can cross-fade them, because each is a separate call
// into a network that re-guesses its depth scale and its horizon every time.
// src/metric3d/README.md, "The camera side", is the rest of it.

#include "core/CameraModel.h"

#include <cstdint>
#include <array>
#include <string>
#include <vector>

namespace app {

// [sh, sw, channels] bytes -> [dh, dw, 3] floats in 0..1, what sampleFace
// takes. Area average, not bilinear: at a 2x downscale bilinear reads two of
// every three source pixels and aliases the structure the normals are made of.
std::vector<float> resize_area(const uint8_t* src, int sw, int sh, int channels,
                               int dw, int dh);

// One camera, as data/DatasetParser.h describes it.
struct GeometryCamera {
    int   model = 0;        // CameraModelType
    int   distortion = 0;   // CameraDistortionType
    int   width = 0, height = 0;
    float fx = 0, fy = 0, cx = 0, cy = 0;
    float dist[kCameraDistortionParams] = {};
    // A camera whose lens no tier represents exactly; the parser fitted it and
    // recorded the true projection. -1 when the tier is exact.
    int   source_model = -1;
    float source_params[16] = {};
};

// Where a split face takes its pixel density: the written map's, or the frame's
// own -- several times the work on a capture much larger than the map, for no
// measured gain (src/metric3d/README.md, "Face size").
enum class FaceRes { Output, Source };

// Ring: the overlapping faces a monocular network needs to cross-fade. Cube: upright
// front, side and back faces, each cropped to what the lens holds -- fewer views to match.
enum class FaceLayout { Ring, Cube };

class GeometryWarp {
public:
    // Split faces: `res`'s density, raised toward `min_face_px` pixels (never
    // past the frame's own), capped at `max_face`; sides land on a multiple of
    // `patch`. Throws std::runtime_error when nothing is visible.
    void plan(const GeometryCamera& cam, int out_w, int out_h, bool split, int patch,
              int max_face, FaceRes res = FaceRes::Output, int64_t min_face_px = 0,
              bool source_indices = false, FaceLayout layout = FaceLayout::Ring);

    // For a model that reads lenses: the frame as it is at out_w x out_h, depth as
    // distance along each ray. A panorama becomes two opposite 200-degree
    // equidistant fisheyes, sized as plan() sizes faces, cross-faded where both reach.
    void planNative(const GeometryCamera& cam, int out_w, int out_h, int patch = 1,
                    int max_face = 0, FaceRes res = FaceRes::Output, int64_t min_face_px = 0);

    bool split() const { return faces_.size() > 1; }
    bool native() const { return native_; }
    // One native face that is the output frame pixel for pixel: sampleFace is a
    // copy, and gather hands a map back as it is, black where the camera has no ray.
    bool gathersAsCopy() const;
    // [outHeight(), outWidth(), 3] bytes made black where no face reaches.
    void blackUnreached(uint8_t* rgb) const;
    int  faces() const { return (int)faces_.size(); }
    int  faceWidth(int k) const { return faces_[(size_t)k].w; }
    int  faceHeight(int k) const { return faces_[(size_t)k].h; }
    int  outWidth() const { return out_w_; }
    int  outHeight() const { return out_h_; }
    // Ray depth exactly where the trainer will read ray depth: a split, or a
    // native frame of a lens wide enough to split (TrainerCore.cpp).
    bool defaultRayDepth() const { return native_ ? native_ray_ : split(); }

    // [faces(), 3, 3], or null for one face. Rows 0 and 1 span the face and
    // carry its half-extent in their LENGTH (unit for a fisheye face); row 2
    // is the unit optical axis.
    const double* faceAxes() const { return axes_.empty() ? nullptr : axes_.data(); }

    // The pinhole face k IS, in its own pixels. Metric3D's depth is canonical
    // to a focal of 1000, so metres are the prediction times faceFocal(k) over
    // 1000; MoGe needs all four to resolve its point map's z shift.
    double faceFocal(int k) const { return faces_[(size_t)k].fx; }
    double faceFocalY(int k) const { return faces_[(size_t)k].fy; }
    double faceCx(int k) const { return faces_[(size_t)k].cx; }
    double faceCy(int k) const { return faces_[(size_t)k].cy; }

    // The resolution to hand `sampleFace`: the source's, downscaled only as
    // far as the densest face is, and NOT the output resolution.
    int sampleWidth() const { return sw_; }
    int sampleHeight() const { return sh_; }

    // [sampleHeight(), sampleWidth(), 3] in 0..1 -> [faceHeight(k),
    // faceWidth(k), 3]. What the camera cannot see is filled mid-grey; a black
    // border reads as an edge to the network.
    void sampleFace(int k, const float* src, std::vector<float>& dst) const;

    // Borrowed [H,W,2] sample-grid coordinates and [H,W] validity until the next plan().
    const std::vector<float>& faceSourcePixels(int k) const { return faces_.at((size_t)k).to_src; }
    const std::vector<float>& faceValidity(int k) const { return faces_.at((size_t)k).valid; }
    const std::vector<int64_t>& faceSourceIndices(int k) const { return faces_.at((size_t)k).source_indices; }
    uint64_t bytes() const;
    // Face pixel centers use 0.5; rays are in the original CV camera frame.
    std::array<double, 3> faceRay(int k, double px, double py) const;
    // Exact projection to original-resolution source pixels, including panorama seams.
    bool faceToSource(int k, double px, double py, double source[2]) const;

    // Per face: [fh*fw] depth in ONE unit across faces, [fh*fw*3] normals in its
    // own frame, [fh*fw] the chance the model answered; any list may be empty.
    // 0 where no face reaches or ANY face masked: "no ground truth here".
    void gather(const std::vector<std::vector<float>>& depth,
                const std::vector<std::vector<float>>& normal,
                const std::vector<std::vector<float>>& mask, bool ray_depth,
                std::vector<float>* out_depth, std::vector<float>* out_normal) const;

private:
    struct Face {
        int    w = 0, h = 0;
        double fx = 0, fy = 0, cx = 0, cy = 0;
        double half = 0;   // an equidistant fisheye's half field of view; 0: a pinhole
        // [fh*fw*2] coordinates in the sampleWidth() grid, NaN where the
        // camera has no ray at all, and [fh*fw] of how much is in frame.
        std::vector<float> to_src;
        std::vector<float> valid;
        std::vector<int64_t> source_indices;
    };

    // One face's claim on one output pixel.
    struct Contrib {
        int32_t face;
        float   px, py;    // where in that face, in its own pixel coordinates
        float   w;         // cross-fade weight, zero at the face's outer edge
        float   sz, sr;    // face z-depth -> this camera's z / distance
    };

    std::vector<double> alignFaces(const std::vector<std::vector<float>>& depth) const;
    void planFisheyes(const GeometryCamera& cam, int patch, int max_face, FaceRes res,
                      int64_t min_face_px);

    std::vector<Face>   faces_;
    GeometryCamera camera_;
    std::vector<double> axes_;   // [faces, 3, 3], empty for one face
    int out_w_ = 0, out_h_ = 0, sw_ = 0, sh_ = 0;
    bool native_ = false, native_ray_ = false;
    // Which faces reach each output pixel. Row offsets rather than a fixed
    // slot per face: only the overlap names more than one.
    std::vector<int64_t> contrib_off_;
    std::vector<Contrib> contrib_;
};

}  // namespace app
