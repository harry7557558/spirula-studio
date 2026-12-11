#pragma once

// Turning what a user picked -- videos, folders of photos -- into the input
// list a dataset run takes, and the settings that list itself decides.
//
// It lives here rather than on the dataset screen because a batch row builds
// the same list from the same paths with nobody watching: two answers to
// "which lens is this capture" would be one answer too many.

#include "app/gui/ColmapRunner.h"
#include "app/gui/DatasetPrep.h"
#include "app/gui/SfmRunner.h"

#include <string>
#include <vector>

namespace gui {

// Every input carries a concrete lens, so a list holding a 360 camera and a
// phone cannot end up applying one of them to the other. An Insta360 capture
// splits into one folder per fisheye lens, which the thin-prism model fits.
std::string default_lens(const PrepInput& s);

// A packed video's lenses, from its frame size: two start as a rig of their own.
// `unstitched` (app::kandao_unstitched) is a file its extension does not give away.
void set_packed_lenses(PrepInput& s, int width, int height, bool unstitched);

// One picked path -> the input it describes, with the defaults its kind wants.
// A folder resolves to the images/ under it and the masks beside them, which
// is what makes the row show the folder that will actually be indexed.
PrepInput make_source(const std::string& path, bool use_found_masks,
                      bool include_subfolders = true);

// Populate has_root_photos and available_subfolders from disk.
void probe_photo_subfolders(PrepInput& s);
// Recompute packed_lenses, pano360_fit.fisheye, and heif using s's SubfolderFilter.
void refresh_photo_input_props(PrepInput& s);

// What only a probe can answer: the 360 packing a file carries and how many
// lens tracks it holds. Asked once per input -- an input already probed costs
// nothing. `builtin`: probe_pano360's.
void probe_sources(std::vector<PrepInput>& sources, const std::string& ffmpeg_exe,
                   const app::Pano360BuiltinGate& builtin = {});

// The sub-folder under images/ each input's frames go into. A lone input keeps
// images/ itself, which is the layout a one-video dataset has always had.
void assign_source_subdirs(std::vector<PrepInput>& sources);

// The camera folders found INSIDE each input, refreshed against what is on
// disk: a capture that arrives split into cam0/, cam1/ is several cameras.
void refresh_subcameras(std::vector<PrepInput>& sources);

// Give the photo folders that look like one rig's lenses (RigGuess.h) a shared
// letter each. `force` replaces the rigs already chosen; otherwise a list
// where any folder is on a rig is left alone, since that was the user's call.
void guess_source_rigs(std::vector<PrepInput>& sources, bool force);

// The output folder this list implies: the dataset itself for a picked images/,
// else a fresh one next to the input -- next to DCIM/ for a camera card's, so
// the run writes nothing among the camera's own files.
std::string default_workspace(const std::vector<PrepInput>& sources);
// Is `path` a DCIM folder or inside one (a camera card's media)?
bool in_camera_folder(const std::string& path);
// Is `ws` one default_workspace() gives these inputs -- the folder itself or
// one of its _2, _3 -- whatever it holds by now?
bool workspace_named_by(const std::vector<PrepInput>& sources, const std::string& ws);

bool any_pano360(const std::vector<PrepInput>& sources);
// An input the probe could place a 360 packing on, read as one or not.
bool any_pano360_fit(const std::vector<PrepInput>& sources);
// Keeps the 360 rows' "same as above" honest: each kind's first row's choice
// is the job's, a row follows only one of its kind straight above it, and
// choosing what the row above has is following it.
void settle_source_pano(std::vector<PrepInput>& sources, app::Pano360Options& pano);
// Each such input's `pano360` as its read (input_pano) picks it, settled
// first; true when one changed.
bool apply_pano_read(std::vector<PrepInput>& sources, app::Pano360Options& pano);
// One input's read asks for a cube map its tracks are too narrow to hold.
bool pano_read_unfit(const std::vector<PrepInput>& sources, const app::Pano360Options& pano);
// `fallback` is the dataset-wide model, as camera_group_models takes it.
bool any_fisheye_or_pano_lens(const std::vector<PrepInput>& sources,
                              const std::string& fallback);

// The pixel size of an input's frames: the video's own, or the first photo in
// the folder. False when nothing could be measured -- a path being typed, a
// folder with no readable image, ffmpeg missing.
bool source_pixel_size(const PrepInput& s, const std::string& ffmpeg_exe,
                       int& w, int& h);

// True when every input measures 2:1, which is what an equirectangular
// panorama is and nothing else is. False when even one cannot be measured:
// a guessed lens is the one mistake that reconstructs into nothing.
bool sources_look_equirect(const std::vector<PrepInput>& sources,
                           const std::string& ffmpeg_exe);

// What keeps "same as above" (an empty per-input model) honest: the first row
// and each row below one of the other kind (360 views or flat) hold a real model,
// a row repeating the one above is emptied, `camera_model` is the first row's.
void normalize_source_lenses(std::vector<PrepInput>& sources,
                             std::string& camera_model);

// The same for the kept frame rate: "^" is a per-input 0, and the first VIDEO
// row's rate lives in `video_fps` (0 = every frame), which is what a preset
// saves. A row stating the rate above it stays: it is its own adaptive group.
void normalize_source_fps(std::vector<PrepInput>& sources, float& video_fps);

// And the LUT: a row choosing what automatic would give it anyway goes back to
// automatic, so it keeps following the rows above it.
void normalize_source_luts(std::vector<PrepInput>& sources);

// One lens for the whole capture, written to every input rather than only the
// first -- the single "Camera / lens" control speaks for all of them.
void apply_lens_to_sources(std::vector<PrepInput>& sources, SfmJob& sfm,
                           const std::string& model);

// The warp decides the lens exactly: a face is a pinhole camera of the field
// of view it was cut at, and a panorama is the spherical model.
void apply_pano_lens(std::vector<PrepInput>& sources, SfmJob& sfm,
                     ColmapJob& colmap);

// Camera sharing for 360 inputs: one camera when every input is a 360 one
// unwrapped in one mode at one width, else one per folder.
void apply_pano_sharing(const std::vector<PrepInput>& sources, SfmJob& sfm,
                        ColmapJob& colmap);

// What the first input's Sequential switch decides for COLMAP, which has one
// matcher for the run: temporal for a video in order, by content otherwise.
// The built-in engine takes each row's order as a sequence instead.
void apply_capture_order(const std::vector<PrepInput>& sources, ColmapJob& colmap);

// The reconstruction settings the LIST decides: the capture order above, a
// dual-lens file is a rig, a 360 file is one camera warped into views. Run
// when the list changes, before any preset is applied over it.
void apply_capture_defaults(std::vector<PrepInput>& sources, SfmJob& sfm,
                            ColmapJob& colmap);

// What a built-in dataset preset has to ask the capture itself: a 360 camera
// writes either two fisheye circles or a 2:1 panorama, and only its frames
// say which -- so it lives here, with the other answers that need a probe.
void dataset_adapt_preset(const std::string& preset,
                          std::vector<PrepInput>& sources, SfmJob& sfm,
                          ColmapJob& colmap, const std::string& ffmpeg_exe);

// ... and the part that must survive a preset applied afterwards: the lens a
// capture is KNOWN to need wins over the one a preset carries, because a
// dual-fisheye clip fitted with a rectilinear model reconstructs into nothing.
void resolve_source_lenses(std::vector<PrepInput>& sources, SfmJob& sfm,
                           ColmapJob& colmap);

}  // namespace gui
