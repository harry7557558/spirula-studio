#pragma once

// Pano360 -- a 360 camera's own frame layout, and the views a dataset wants
// out of it.
//
// One place owns the geometry: what a GoPro's two tracks hold, the plan that
// turns it into equirectangular or a ring of pinhole faces, and the resampler
// both decode paths apply. ffmpeg is asked only to decode and to cut the
// tracks up; its own `v360=eac` insets every face by 2 px, which puts a 4 px
// step across the seam between the two tracks. docs/datasets.md records where
// the layout numbers were measured.

#include "sfm/core/Telemetry.h"   // LensCalibration, a plain struct

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace app {

// What a camera's tracks hold: one equi-angular cube map across two (a MAX), a
// panorama per track (no file met so far: those were cube maps repeating a
// lens), or two fisheyes its maker calibrated, stitched here (.insv, .OSV ...).
enum class Pano360Packing { Eac, Sphere, Fisheye };

// A Fisheye packing's lens: its calibration in its own picture's pixels, posed
// in the rig (the first lens's frame), and where that picture is in the canvas.
struct Pano360Lens {
    sfm::LensCalibration cal;
    int x = 0, y = 0;
};

// Eac: a 3x2 cube map, a `strip` of overlap at the seam down each track's side
// faces. Sphere: a panorama per track, `margin` px of padding a side. Fisheye:
// the two tracks side by side, or one holding both lenses. docs/datasets.md.
struct Pano360Layout {
    Pano360Packing packing = Pano360Packing::Eac;
    int track_w = 0, track_h = 0;
    // EAC face side, the panorama's quarter, or a fisheye's pixels a quarter turn.
    int face = 0;
    int strip = 0;                // Eac: inserted at each of the two split points
    int margin = 0;               // Sphere: cut off each side of a track
    // The lenses whose halves of the sphere are read (SphereLenses.h): bit 0
    // looks along +z, the first track's middle or lens, bit 1 along -z.
    int lenses = 3;
    std::vector<Pano360Lens> fisheye;
    bool packed = false;          // Fisheye: both lenses in the one track
    // The camera frame turned upright, row major: rig from level. Identity but
    // for a fisheye, whose rig is its first lens and may lie on its side.
    float level[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    bool valid() const { return face > 0; }
    bool sphere() const { return packing == Pano360Packing::Sphere; }
    bool is_fisheye() const { return packing == Pano360Packing::Fisheye; }
    bool uses(int lens) const { return (lenses >> lens) & 1; }
    int lens_count() const { return (lenses & 1) + ((lenses >> 1) & 1); }
    bool operator==(const Pano360Layout& o) const;
    bool operator!=(const Pano360Layout& o) const { return !(*this == o); }
    int canvasW() const {
        return is_fisheye() ? (packed ? track_w : 2 * track_w) : sphere() ? 4 * face : 3 * face;
    }
    int canvasH() const { return is_fisheye() || sphere() ? track_h : 2 * face; }
};

// What the camera itself says its two tracks are, when the file says: a GoPro's
// PRJT and the PMOD beside it, as sfm::VideoProjection carries them. Copied
// rather than included so that the geometry here needs nothing off a container.
struct Pano360Meta {
    std::string projection;
    std::vector<uint32_t> mode;
};

// Two equal tracks whose shape is a cube map, as every MAX and MAX 2 mode is.
bool pano360_detect(int tracks, int width, int height, const Pano360Meta& meta,
                    Pano360Layout& out);

// `packing` placed on two `width` x `height` tracks whatever the tags say: as
// pano360_detect places it where it fits, else a panorama from PMOD's padding
// or the shape. False only where a cube map's three faces do not fit across.
bool pano360_place(Pano360Packing packing, int width, int height, const Pano360Meta& meta,
                   Pano360Layout& out);

// One grey frame of the first track at any width, read two ways: how well the
// seam overlaps repeat one strip over (`strip`, as gradients), and how well
// the second lens's half faces repeat the first's turned 180 degrees (`repeat`).
struct Pano360Evidence {
    float strip = 0.0f, repeat = 0.0f;
};
bool pano360_evidence(const Pano360Layout& l, const uint8_t* grey, int width, int height,
                      Pano360Evidence& out);

// What a few frames' evidence settles on: two lenses, one lens shown twice, or
// neither yet (a dark or featureless start).
enum class Pano360Verdict { Undecided, BothLenses, OneLens };
Pano360Verdict pano360_verdict(const std::vector<Pano360Evidence>& frames);

// Two fisheye lenses their maker calibrated (sfm::video_lenses: lens k on track
// k, or in slot k of one packed track), stitched at the seam between them.
// False where they are not two fisheyes the tracks' sizes fit.
bool pano360_fisheye(const std::vector<sfm::LensCalibration>& lenses,
                     const std::vector<std::pair<int, int>>& tracks, Pano360Layout& out);

// The file says it is a 360 packing -- only a .360 names a projection -- and it
// is not one this build can place. For the line that says the tracks are being
// left as they are, instead of quietly treating them as two ordinary lenses.
bool pano360_unsupported(int tracks, int width, int height,
                         const Pano360Meta& meta);

// One column range of a track, and where it lands in the canvas row. Each
// overlap is cut at its middle, which is where the two lenses' copies of the
// seam meet, so a bilinear tap either side of the cut stays on its own lens.
struct Eac360Slice {
    int src_x = 0, dst_x = 0, width = 0;
};
std::vector<Eac360Slice> eac360_slices(const Pano360Layout& l);

// A track pixel's viewing direction, unit, in the frame Pano360View::rot maps
// into. False inside an EAC overlap strip, in the half of a lens the layout
// does not read, and outside the track.
bool pano360_direction(const Pano360Layout& l, int row, float x, float y,
                       float dir[3]);

// pano360_direction run backwards: the track (`row`) and the pixel in it a
// direction is read from, for a reader that samples the tracks as decoded.
void pano360_source(const Pano360Layout& l, float x, float y, float z, int& row, float& tx,
                    float& ty);

enum class Pano360Mode { Off, Faces, Equirect };

// Which packing a file is read as. Stored in presets by number: append only.
enum class Pano360Read { Auto, Eac, Sphere };

struct Pano360Options {
    Pano360Mode mode = Pano360Mode::Off;
    Pano360Read read = Pano360Read::Auto;
    // What a dual fisheye with its lenses calibrated is stitched into; Off
    // keeps its lenses as recorded. The GUI's default for such an input.
    Pano360Mode stitch = Pano360Mode::Off;
    int   size = 0;         // face side, or equirect width; 0 = from the layout
    // How the camera was held, degrees. Applied to the whole sphere, so a
    // 180 roll turns an inverted mount's views the right way up.
    float yaw = 0.0f, pitch = 0.0f, roll = 0.0f;
};

// What a probe made of a file: `found` is what Auto reads it as, its lenses
// as its frames say, and each packing as pano360_place puts it on the tracks,
// so the user can overrule. A dual fisheye has only `fisheye`, the stitch.
struct Pano360Fit {
    Pano360Layout found, eac, sphere, fisheye;
    bool any() const { return found.valid() || eac.valid() || sphere.valid() || fisheye.valid(); }
    bool operator==(const Pano360Fit& o) const {
        return found == o.found && eac == o.eac && sphere == o.sphere && fisheye == o.fisheye;
    }
    bool operator!=(const Pano360Fit& o) const { return !(*this == o); }
    // The layout `read` asks for, reading `lenses` (0: those the frames said),
    // or `found` where that packing has no room (fits says which).
    Pano360Layout chosen(Pano360Read read, int lenses = 0) const;
    bool fits(Pano360Read read) const {
        return read == Pano360Read::Auto || !any() || fisheye.valid() ||
               (read == Pano360Read::Sphere ? sphere : eac).valid();
    }
};

// One image per frame. The camera frame is x right, y down, z forward, `rot`
// maps a view-space ray into it, and `fov` is the HORIZONTAL one -- a view
// narrower than it is wide is half a cube face, not a cropped one.
struct Pano360View {
    std::string dir;        // "cam0"...; empty when the plan makes one image
    int   width = 0, height = 0;
    float fov = 0.0f;       // 0 = equirectangular
    float rot[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};   // row major
};

// Faces: five views per lens read, its axis face and the near half of its four
// sides, each fed by ONE lens (docs/datasets.md); a panorama pair, six. Equirect
// leaves a lens not read black (SphereLenses.h). Both upright by `level`.
std::vector<Pano360View> pano360_views(const Pano360Layout& l,
                                       const Pano360Options& o);

// What `size` = 0 resolves to: the face side, or the panorama's width.
int pano360_default_size(const Pano360Layout& l, const Pano360Options& o);

// Where each output pixel reads from the canvas, negative where nothing is read
// (black); ~8 bytes a pixel, built once per view. A stitch's seam band also
// reads the other lens: `blend` holds that tap and its weight, by pixel, in order.
struct Pano360Blend {
    uint32_t at = 0;
    float x = 0, y = 0, w = 0;
};
struct Pano360Remap {
    int width = 0, height = 0;
    std::vector<float> x, y;
    std::vector<Pano360Blend> blend;
};
void pano360_remap(const Pano360Layout& l, const Pano360View& v,
                   Pano360Remap& out);

// Bilinear gather into `out` (width*height*3 bytes) from a tightly packed RGB
// canvas. `threads` <= 0 uses every core.
void pano360_apply(const Pano360Remap& m, const uint8_t* canvas, int canvas_w,
                   int canvas_h, int threads, uint8_t* out);

// The frames laid out as one canvas, tightly packed RGB. A cube map reads both
// tracks whatever lenses are, each lens's half faces being split across them;
// a panorama pair holds the whole sphere twice and reads only the first.
void pano360_canvas(const Pano360Layout& l, const uint8_t* track0,
                    const uint8_t* track1, uint8_t* out);

// Whether the canvas needs the second track decoded at all.
inline bool pano360_needs_track1(const Pano360Layout& l) {
    return l.is_fisheye() ? !l.packed : !l.sphere();
}

// A 360 camera's one-image formats hold both fisheye circles side by side at 2:1
// (an Insta360 .insp, .lrv, .prx, a DJI .lrf) or stacked at 1:2 (a QooCam .mp4), or one lens
// at 1:1. Any other shape takes the nearer of 2:1 and 1:1, with `exact` false.
int packed_lens_count(int width, int height, bool& exact);

// The size of each of `lenses` lenses cut along the frame's longer side.
void packed_lens_size(int width, int height, int lenses, int& out_width,
                      int& out_height);

// Lens `lens` of `lenses` along the frame's longer side, as its own tightly
// packed image.
void packed_lens_crop(const uint8_t* px, int width, int height, int channels,
                      int lenses, int lens, std::vector<uint8_t>& out,
                      int& out_width, int& out_height);

// A Kandao camera's recording, known by the `kfix` or `kvar` box its MP4 ends
// with, where the extension is a plain .mp4.
bool kandao_recording(const std::string& path);

// Whether such a recording of `width` x `height` frames left the lenses apart:
// always at 1:2, since stitching makes 2:1, else when kfix lists two lenses or
// says STITCHED=0; never where it says STITCHED=1 (Kandao Studio's) or STEREO=1.
bool kandao_unstitched(const std::string& path, int width, int height);

// An Insta360 .insp photo or .lrv / .prx proxy, or a DJI .lrf / Xtra .xrf proxy,
// by its name: one or two fisheye circles packed into each frame.
bool packed_lens_path(const std::string& path);

// The lenses packed into each `width` x `height` frame of a one-track file:
// a file known by that name by its shape, a Kandao recording where it left
// them apart; 0 for any other. What extraction cuts apart, tracking follows.
int file_packed_lenses(const std::string& path, int width, int height);

// Decodes what the canvas needs and cuts it to size, leaving the result on
// `pano360_canvas_pad`. `pre` ("fps=6") runs on the canvas, so ffmpeg never
// scales a frame that selection will throw away.
std::string pano360_graph(const Pano360Layout& l, const std::string& pre);
inline const char* pano360_canvas_pad() { return "canvas"; }

}  // namespace app
