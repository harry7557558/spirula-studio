#pragma once

// FrameMask -- the part of every frame that is never scene.
//
// A fisheye border, a watermark, a timestamp and the rig holding the camera
// are all fixed in image space for a whole capture, so they are geometry
// rather than segmentation: no model, no per-frame inference, one stencil per
// camera intersected with whatever else masking produced.
//
// Shapes are normalized to the image (x, rx by width; y, ry by height) so one
// stencil serves every resolution the same frames are stored at.

#include <atomic>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace app {

struct MaskShape {
    enum class Kind { Ellipse, Rect, Path, Stroke, Bezier };
    Kind  kind = Kind::Ellipse;
    bool  remove = false;           // false = keep what is inside
    float cx = 0.5f, cy = 0.5f;     // rect: the two corners go in cx,cy / rx,ry
    // Stroke: its half-width per axis, so a brush stays round on any aspect.
    float rx = 0.5f, ry = 0.5f;
    // x,y pairs. Path: 3+ corners, closed, even-odd. Stroke: 1+ points of a
    // round-capped polyline. Bezier: 2+ anchors (core/CubicBezier.h), closed.
    std::vector<float> pts;
};

// Shapes are applied IN ORDER, each one adding its inside to what is kept or
// taking it away, so the last shape covering a pixel decides it. That is what
// lets a crescent be cut: a box takes a band out and an ellipse over it puts
// most of the band back. The base is the whole frame, unless the first shape
// keeps -- then it is what defines the region and there is nothing before it.
struct FrameMask {
    std::vector<MaskShape> shapes;
    // The lens's edge: what lies outside it is removed whatever the shapes keep,
    // so drawn keep shapes narrow it (issue #432). The fitted circle, an
    // ellipse, or a path where it is known exactly (SphereLenses.h).
    std::optional<MaskShape> border;
    // An image whose dark pixels are dropped, intersected with the shapes. The
    // escape hatch for a region no ellipse or rectangle describes.
    std::string image;
    bool empty() const { return shapes.empty() && image.empty() && !border; }
};

// "ellipse 0.5,0.5,0.49,0.49; -rect 0.2,0.9,0.8,1; path 0.1,0.1,0.9,0.1,0.5,0.9":
// ';'-separated, '-' removes; rect, ellipse, path, stroke (rx, ry, points) and
// bezier (six numbers an anchor) as MaskShape stores them. File: FrameMaskSvg.h.
bool parse_mask_shapes(const std::string& spec, std::vector<MaskShape>& out,
                       std::string& error);
std::string format_mask_shapes(const std::vector<MaskShape>& shapes, bool exact = false);

// 255 = keep: inside every keep-shape (or everywhere, when the stencil has
// none), minus every remove-shape, outside `border` and the dark pixels of `image`.
bool rasterize_frame_mask(const FrameMask& m, int width, int height,
                          std::vector<uint8_t>& out, std::string& error);

// Any image file as 0/255 at its own size, keeping a mask's 128 band (the sky,
// kMaskSegment) for the editor and the folds. Used for FrameMask::image and to
// intersect with masks that are already on disk.
bool load_stencil(const std::string& path, int& width, int& height,
                  std::vector<uint8_t>& out);

// The header only, without decoding.
bool image_size(const std::string& path, int& width, int& height);

// Any image file as interleaved 8-bit RGB. The GUI's preview reads its frames
// through this so that a build without the inference layer still has one.
bool load_rgb(const std::string& path, int& width, int& height,
              std::vector<uint8_t>& out);

struct BorderDetectOptions {
    int   samples = 24;         // frames read per camera
    int   dark = 16;            // luma at or below this counts as black
    float shrink = 0.01f;       // pull the boundary in, fraction of its radius
    int   rays = 360;
    float tolerance = 0.006f;   // a ray's edge this far off r is not on the circle
    float min_support = 0.1f;   // fraction of the rays that must be on it
    float max_outside = 0.3f;   // fraction of the frame past 1.1 r allowed to be busy
};

// How the lens was told from the scene. Activity leads and puts the edge where
// the scene stops, inside any lit barrel; Dark answers a capture too still for
// it, and stops at the black.
enum class BorderCue { None, Dark, Activity };

struct BorderDetect {
    bool      found = false;
    MaskShape shape;             // keep-inside circle, `shrink` applied
    BorderCue cue = BorderCue::None;
    float     residual = 0.0f;
    float     dark_fraction = 0.0f;
    float     kept_fraction = 1.0f;
    int       frames = 0;        // frames actually read
    int       width = 0, height = 0;
};

MaskShape shrink_border(MaskShape shape, float shrink);
// The part of a width x height frame that `shape` alone keeps, 0..1.
float kept_fraction(const MaskShape& shape, int width, int height);

// Reads `samples` frames spread across `files` and fits the boundary of the
// image circle. `files` is one camera's frames, in capture order.
BorderDetect detect_fisheye_border(const std::vector<std::string>& files,
                                   const BorderDetectOptions& o);
// One lens across several captures: `samples` frames of each, fitted as one.
BorderDetect detect_fisheye_border(const std::vector<std::vector<std::string>>& captures,
                                   const BorderDetectOptions& o);

// The same, folding frames in one at a time: 24 of a 360 camera are 265 MB.
// `add` scales a frame of another size onto the first's grid and ignores one
// of another aspect.
class BorderAccumulator {
public:
    BorderAccumulator();
    ~BorderAccumulator();
    BorderAccumulator(const BorderAccumulator&) = delete;
    BorderAccumulator& operator=(const BorderAccumulator&) = delete;

    void add(const uint8_t* px, int width, int height, int channels);
    int  frames() const;
    BorderDetect finish(const BorderDetectOptions& o) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// ---------------------------------------------------------------------------
// Applying a stencil to a folder of frames
// ---------------------------------------------------------------------------

// One camera's decision: the shapes drawn on it, and whether its lens circle is
// fitted. Both, because a dual-fisheye file's two circles differ by about 1% of
// the radius, and whatever drew the shapes only ever saw one of them.
struct CameraStencil {
    FrameMask mask;
    bool  detect_border = false;
    float shrink = 0.01f;      // overrides BorderDetectOptions::shrink
    bool empty() const { return mask.empty() && !detect_border; }
};

// One input's: shared by all of its cameras, except those listed in `cameras`
// by the folder their frames land in ("cam1", a 360 view, a photo subfolder --
// group_frames_by_camera's keys), which get their own instead.
struct FrameStencil : CameraStencil {
    std::map<std::string, CameraStencil> cameras;
    bool per_camera() const { return !cameras.empty(); }
    const CameraStencil& for_camera(const std::string& camera) const {
        const auto it = cameras.find(camera);
        return it == cameras.end() ? *this : it->second;
    }
    bool empty() const {
        for (const auto& [name, c] : cameras)
            if (!c.empty()) return false;
        return CameraStencil::empty();
    }
};

// The detection must have shrink=0; the stencil supplies the adjustment.
bool edit_detected_border(CameraStencil& stencil, const BorderDetect& border);

// A saved set of drawn areas: `shapes` for every camera, except each camera
// `cameras` names, which gets its own. A per-camera set is one SVG per camera.
struct MaskSet {
    std::vector<MaskShape> shapes;
    std::map<std::string, std::vector<MaskShape>> cameras;
    bool per_camera() const { return !cameras.empty(); }
    bool empty() const;
};
// What an input draws, as one list when every camera draws the same.
MaskSet mask_set_of(const FrameStencil& stencil);
// Replaces every drawn shape of `stencil` with `set`'s; the border fit stays.
void apply_mask_set(FrameStencil& stencil, const MaskSet& set);

// Image files under `dir`, grouped by the folder holding them -- a folder is a
// camera, which is what a multi-track extraction writes (cam0/, cam1/). Keys
// are relative to `dir`, "" for `dir` itself; each list is sorted.
std::map<std::string, std::vector<std::string>> group_frames_by_camera(
    const std::string& dir, const std::vector<std::string>& skip_dirs = {});

struct FrameStencilRun {
    std::string image_dir, mask_dir;
    // Masks the stencil is intersected with, mirroring the image tree. "" is
    // mask_dir itself, which is how a segmentation pass folds its own output
    // in; naming another folder is how masks that came WITH the photos do.
    std::string merge_dir;
    // Those masks mark what to REMOVE, not what to keep. Applied on read, so
    // what this writes is in the one convention everything else reads.
    bool flip_merge = false;
    FrameStencil stencil;
    BorderDetectOptions detect;
    bool replace = false;      // ignore masks already in mask_dir
    bool dry_run = false;      // resolve the shapes and report, write nothing
    std::vector<std::string> skip_dirs;   // subtrees of image_dir not to walk
    // Extraction supplies just the frames it wrote, not other photos under image_dir.
    std::map<std::string, std::vector<std::string>> frames;
};

struct FrameStencilSinks {
    std::function<void(const std::string& camera, int64_t frames)> camera;
    // What this camera ended up with. `border` describes the fit when the
    // stencil asked for one; `border.found` is false when it did not.
    std::function<void(const std::string& camera, const FrameMask&,
                       const BorderDetect&)> resolved;
    std::function<void(int64_t done, int64_t total)> progress;
    const std::atomic<bool>* cancel = nullptr;
};

// Writes one mask per image into `mask_dir`, mirroring the image tree.
// Returns how many were written, or -1 with `error` set.
int64_t apply_frame_stencil(const FrameStencilRun& run,
                            const FrameStencilSinks& sinks, std::string& error);

// Mask bytes as the dataset screen writes them: the trainer's
// segment_and_ignore convention (TrainConfig mask_mode). Binary readers take
// the segment class, the sky, as keep; SfM and dense drop it.
inline constexpr uint8_t kMaskIgnore = 0, kMaskSegment = 128, kMaskKeep = 255;

// Marks `match` (mw x mh, 0 = matched, sampled nearest) into `mask` as
// kMaskSegment wherever `mask` still keeps; ignore stays ignore.
void fold_segment(std::vector<uint8_t>& mask, int w, int h, const std::vector<uint8_t>& match,
                  int mw, int mh);

// The mask at `path` as classes at w x h, kMaskKeep where there is no file.
// `flip`: a binary mask painting what to REMOVE.
std::vector<uint8_t> read_mask_classes(const std::string& path, int w, int h, bool flip);

// `masks` as COLMAP reads them (nonzero = keep) into `out`, one per image of
// `image_dir` that has one: segment dropped, and ignore too unless
// `segment_only`. Returns how many, or -1.
int64_t binary_mask_tree(const std::string& image_dir, const std::string& masks, bool flip,
                         bool segment_only, const std::string& out,
                         const std::atomic<bool>* cancel, std::string& error);

}  // namespace app
