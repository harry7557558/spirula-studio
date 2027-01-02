# Rendering a photo or a video

Render mode turns a model on the viewer screen into a picture or a film: a
camera move laid out as keyframes, a lens, the models to show and how the
picture passes from one to the next, and a file at the end. It is phase 6 of
[gui-editing-plan.md](gui-editing-plan.md) and lives in `src/app/gui/render/`;
the GPU video encoder it feeds is `src/video/VideoEncoder.cpp`.

```
RenderProject    the move, the lens, the output, the shots: one JSON file
Trajectory       keys -> a camera at any time
FlightFit        a move flown by hand -> keys
ThinLens         depth of field: a lens as cameras across its aperture, autofocus
FrameRenderer    one frame: every model drawn by its own renderer, composited
FrameSink        where frames go: image files, a GIF, or an encoder process
GifWriter        animated GIF: a palette per frame, ordered dither, LZW
ShotFrames       a moment of the project -> what FrameRenderer draws
RenderOutput     frame count, size, encoder choice and the sink of an export
RenderSession    the mode: viewport interaction, preview, playback, export
RenderCli        `spirula render`: the same export with no window
RenderPanel.cpp, RenderTimeline.cpp    its panel and its timeline
```

## Getting in

The viewer screen has a **Render photo or video** button on its toolbar and a
**Render** button on every pane; the pane's model becomes the primary one, and
every other open model is a source a shot can show. A finished training run offers
**Render photo or video** and **Edit the model** under *Train again*: both open
the run's model on the viewer screen and go straight into the mode.

A camera project dropped on the window opens its first model on the viewer
screen, the render on it with the project, and so the other models it names
(`GuiApp::open_render_project`).

Editing and rendering switch into each other from either panel. The editor
stays open behind the render, so what it deleted or moved is what is filmed.

Keys are picked the same way in the viewport as in the list: a click takes
one, Ctrl toggles, Shift takes the run from the last one clicked, and a click
on nothing (or Ctrl+D) takes none. Numeric-pad . frames the selected cameras,
or all of them, as it frames the selection in the editor
(`ViewportInteractor::frame_bounds`, `ViewportPanel::frame_view`: the view
glides to it from the direction it had). A click on the viewport or the panel stops
playback before it lands, and the lens section holds its key while playing,
so what was under the pointer is still there.

## Coordinates

Poses are stored in the **primary model's saved coordinates**: its file's
frame with the editor's placement applied. That is the frame a model trained
from the same dataset shares, so a project made on one run re-renders on the
next. Every source is taken to share it (a dataset, its splats and a mesh made
from them do) unless the comparison view's Auto-align found otherwise, and then
it is brought into it by that. The hand placement of a pane is ignored.

A project records the placement it was laid out against, and the keys follow
the model: turn it in the editor and the move turns with it
(`RenderSession::follow_placement`). A save that writes the placement into
the file is remembered, so the model read back from it -- the same place in
the world, now with no placement -- does not move the keys a second time.
Opened against another placement of the same model a project is carried
across the difference, and a model saved moved gets moved copies of its
projects beside it (`copy_moved_projects`) while the originals stay.

*Up* comes from the dataset when there is one (the parsers' levelling guess,
`ParsedDataset::normalized_rotation`, found through the run's `config.json`
and moved by its `scene_transform.json`). A point cloud's is the one its
pane shows: the guess while *auto-level* is on, else the file's own +Z --
off by default for a frame that was measured or saved from the editor. A
model turned in the editor was levelled by hand against the pane, so its up
is the pane's, not the guess turned along with it (`RenderSession::scene_up`).
So is one saved turned: a point cloud keeps auto-level off, and a splat or
mesh saved moved has its run's cameras carried by the move
(`SourceInfo::dataset_to_file`). Only this session knows that move -- the file
records nothing -- so the same file opened later takes its run's guess again.
Until a second key is laid out up follows all of these as they change
(`follow_scene_up`); after that it turns with the keys. A model nothing
levels offers *Take up from the view*. Up decides how an orbit turns, how an aimed camera stays
level and which way the sweep travels. An orbit started from a view steeper
than 60 degrees is tipped to 30, since from overhead it would only spin.

## The motion

Click the time display during playback or while paused.
Set duration changes the end without moving keys. Extra time holds the
final view. Retime scales key and shot times, transition timing and both
ranges. To shorten across content, Delete later content samples the camera
at the cut and removes later keys and shots. The new endpoint can change
spline interpolation. Auto duration follows the last key or loop end again
and keeps later shots.

Every channel -- position, rotation, look-at target, roll, log focal length --
is a cubic through the keys on one shared parameter, so a stop or an eased
end stops all of them together. The *Curve* decides the slopes at the keys:

- **Smooth spline (C2)**, the default: the interpolating cubic B-spline, one
  tridiagonal solve per channel, so speed *and* acceleration are continuous
  through every key. Free ends have zero second derivative; a key marked
  *Stop here*, and the ends when *Start and stop gently* is on, have zero
  slope and split the solve there.
- **Catmull-Rom**: the local time-weighted slope, scaled by `1 - tension` and
  limited on the whole vector (no faster than three times the slower
  neighbouring chord, easing off as the path doubles back). Only C1; moving
  a key changes less of the path.
- **Straight lines**.

The parameter is key time, unless *Constant speed* is on: then it is the
distance along the keys, so unevenly timed keys cannot make the spline
overshoot, and time is warped by arc length (a 48-samples-per-segment
table). The keys between the ends are then passed when the path says, not at
their own times: `Trajectory::key_times` runs the warp backwards, and the
timeline, a click on a key and the per-key looks all use those times; the
interior keys' own times are shown read-only. *Space evenly* is about times,
so it turns constant speed off (and says so). A **closed loop** adds a knot back at the first key and solves the
spline cyclically (Sherman-Morrison); a rotation that makes a full turn comes
back as -q, which the cyclic system carries as a sign. A loop's video leaves
out its last frame, which would be its first again.

Rotations are the normalized spline of hemisphere-aligned quaternions. Between
two aimed keys the rotation is instead derived from the interpolated position,
target and roll, which keeps an orbit on its subject. Roll turns the short way
too, and a loop keeps whatever full turns it makes in a lap. The projection and
the distortion tier cannot be blended and change at the key; the zoom glides.

The first key always has a lens of its own; any other may, or takes one in
between (`RenderProject::lens_at`): log focal length and the distortion
coefficients glide in key time between the nearest keys before and after that
have one, held past the last (a loop glides back to the first) and held
across a change of projection.

Editing keys keeps the move: a key added between two others goes where the
camera already passes (`add_key`); a deleted key's own lens passes to the next
key that has none, so the zoom still gets there; R turns one camera about its
middle; with several selected, G and R move and turn them about the pivot --
origin, median or mean -- aim points included, and S spreads their positions
alone, so a widened orbit still looks at its subject (S on one camera is its
zoom). An axis pressed twice with several selected -- R X X, G Z Z -- works on
each in its own frame and about itself: the step the camera clicked last
takes in its frame, carried into every other's (`apply_xform`), so R X X
tilts every camera of an orbit by one pitch and G Z Z dollies them all along
their own view. *Look at a point* and *Pick point* (T) take several keys at
once too. Deleting from the viewport refits the keys left to the old
path (`refit_keys`): Levenberg-Marquardt on a numeric Jacobian over each key's
position and its aim point or a rotation vector, matching position and
rotation at 12 samples per key, a radian weighing one scene unit; the times
and lenses stay. Deleting from the panel or the timeline takes the key out and
nothing else. *Smooth keyframes* makes the motion smoother, moving what
*What* leaves free: the poses at their times, pulled towards their
neighbours' line with Taubin's second outward pass so a loop does not
shrink; the times along the same path, so the speed between keys -- the way
from one to the next, turning included, over its time -- changes gradually
from gap to gap, each run between keys that keep their time (the ends, the
stops, keys not selected) keeping its length (`smooth_key_speeds`); or both.
Evening the gaps instead, as it first did, made a fitted flight jerkier: its
keys crowd where the path bends, so equal times made unequal speeds. A press
is kept only if the camera accelerates less over the whole move
(`motion_energy`, 30 samples a second, a radian weighing the scene's size);
failing that it is tried at half the strength, and at worst changes nothing
and says so.

### Editing keys on the timeline

Drag across the key row to select a group without moving the playhead.
Drag a selected key to move the group. Its first key stops at zero.
Click and release one key without dragging to select just that key.

Copy or cut the selection and paste at the playhead. Shift+D previews a
duplicate. Click or press Enter to place it, or cancel with Escape or a
right-click. Cutting or pasting with Constant speed on keeps the displayed
times and switches Constant speed off. Copying alone leaves it on.

When a pasted key lands within half a frame of an existing one, choose
**Replace** to overwrite matching keys only, **Append** to start one second
after the end, or **Insert and shift** to make room. Insert shifts later
keys and shot starts by one second for a single key or by the group's
duration plus one frame. A shot starting at zero stays there.

## Flying a path

*Fly a path* records the viewport's own camera while the user flies it -- any
navigation mode, mouse, keys or a gamepad; the keys and the corner picture
step aside meanwhile -- and Enter turns the flight into keys
(`FlightFit.cpp`), Esc throws it away:

1. The still stretches at either end go: within half a percent of the scene
   (a radian of turn weighs the scene's size) of where it rests.
2. It is resampled evenly at 30 per second and smoothed over a twentieth of
   a second, to the ends, against a hand's jitter and the window's hitches.
3. It is timed anew. A step of recorded length dt that covers ds, turning
   included, takes dt^g (ds / v)^(1-g), v the median pace of the moving part.
   *Timing* g = 1 is the flight as flown, stops and all; g = 0 one steady
   pace, which rushes through a cramped stretch; between, the output pace is
   v_flown^g v^(1-g), so a stop costs nothing and the slow parts stay a
   little slow. *Length* scales the result.
4. Keys are chosen greedily: the two ends, then in every stretch between two
   keys where the spline through them strays furthest past the tolerance --
   *Detail*, 3% of the scene and 4 degrees down to 0.2% and 0.3 degrees -- a
   key at that sample, until none strays. The keys play on a spline with no
   easing, the first with the lens the flight was flown through.

The settings refit on letting go, as long as the keys are still the fit's.

## One frame

Orthographic is available for photos, videos and frame sequences. Its FOV uses
the same reference distance as the viewport; that distance is saved with the
lens in project world units and interpolated with the zoom. Capturing a view
preserves its framing, including when models have different normalizations or
the whole project is scaled. Orthographic lenses have no distortion, and both
the splat renderer and the mesh/point preview cull geometry behind the camera.

`FrameRenderer` draws each model with the renderer the viewer already uses,
at the output size:

- **splats**: the engine through a `RenderWorker` of its own, in the raw mode
  (`ViewRequest::raw`): no overlays, the lens distortion passed through, and
  RGBA premultiplied over nothing, alpha = 1 - transmittance;
- **points and meshes**: `PreviewRenderer` into its own FBO, cleared
  transparent, with the render styles (`PreviewStyle`): square, circle,
  Gaussian or sphere points, lens distortion in the vertex projection, and a
  clip plane for the sweep. Nothing is drawn where the lens folds over itself:
  the shader runs the engine's `is_valid_distortion` test (`lens_valid`), per
  point and per mesh fragment, as the splats already are. A soft point's
  sprite is 2.4 times its size, so that its half-maximum -- how wide it looks
  -- spans the size asked for.

Two layers at most meet in one GLSL compositing pass: a mix through a mask
(crossfade, wipe, iris), one over the other (the 3D ones, where each layer
has moved or cut itself), or -- for a shot leaving its own way -- each layer
on its own, faded, masked or zoomed as its own transition says, the new one
over the old; then two tints (a dip, then the fades) and the background.
Readback is one `glReadPixels` of the result.

Behind each layer is its model's trained sky, looked up along the camera's
rays in that model's frame, or the project's panorama, looked up against the
primary model's axes levelled so `up` is +Z (`panorama_rows` in
`render/Panorama.cpp`, shared with the viewport's background). How its axes
turn into those is `background_axes`: Y-up to Z-up puts the top row on `up`
and the middle column on -Y, Spirula's Y-up sky layout; Unchanged reads it
in the model's training axes; Z-up to Y-up is the opposite turn. Absent, it
is what the file names (`ckpt::sky_image_frame`): a Spirula sky by its `SPRL`
chunk, an older untagged `background.webp` as training axes, anything else
Y-up to Z-up. The heading then turns it about `up`. The panorama is tone mapped from linear light with the curve of the model in
front of it, as that model's sky is; when a layer fades over nothing it stays
under the frame rather than fading with the layer.

A frame is a list of passes, one per layer and look. A `RenderWorker` keeps a
single latest-wins request slot, so a second request to the same worker
before the first came back replaced it and the frame waited forever: the
cause of previews that stopped playing with several models, and of exports
stuck at one frame and then at 0 after a cancel. Each worker now gets one
pass at a time, a pass that has not come back in 60 s is given up with an
error, and starting or cancelling an export abandons whatever was in flight.

A model's look can change at a keyframe (`Keyframe::looks`): between two keys
that set one, sizes glide and anything that can only be one thing or the
other -- colour on or off, shading, point shape, SH degree, primitive -- is
rendered both ways and mixed on screen by how far along the time is. The
model's own style is the look at the first key.

Effects that rewrite splats -- *Grow in* scales them up from 2% while they
fade in, *Sweep* hides those past the level with a soft band -- need the
splats host-side. They are read from the file on first use, rewritten per
frame under OpenMP and uploaded with `engine_scene_update` inside the render's
`before_render` hook, under the engine lock, and put back in `after_render`,
so the viewport never sees a half-applied frame. Splats deleted in the editor
stay deleted: the rewrite starts from the editor's survivors.

A mesh under a fisheye or equirectangular lens is projected per vertex, so a
long triangle keeps straight edges where the lens would bend them; the splats
and the points are exact. Splats render with the primitive *Render as* names,
*Automatic* unless one is chosen
(`resolve_primitive`): 3DGUT where 3DGS smears -- the whole sphere, or a lens
whose distortion folds over itself somewhere in the frame, which
`lens_needs_ut` finds by the engine's `is_valid_distortion` on a grid twice
the frame's size -- and elsewhere what the model was trained as, Mip or 3DGS,
since 3DGUT cuts a large splat near the camera along its square tiles. A 3DGS
or Mip splat that crosses an equirectangular frame's seam is drawn on both
sides: the tile pass bins it a second time one image width over, and the
rasterizer measures each pixel from the copy nearest its tile
(`ProjEllipseView::wrap_x`). Near the poles the 2D ellipse still smears,
which is why the whole sphere goes to 3DGUT. The
viewport, which never distorts, keeps its own three and the model's own
default.

The keys are drawn with the web viewer's frustum (`data/FrustumTemplate.h`,
viewer/js/dataset.js `frustumTemplate`, which the viewport's own dataset
cameras now use too): the border at 16 segments an edge through
`camhost::generate_ray`, gridlines at twice that over a wide lens, a globe of
8 meridians and 3 parallels for the whole sphere, and lines from the apex to
the four corners in 4 pieces -- behind the camera too, for a fisheye past
180 degrees. They are all one size in the world: the viewport's rule for a
set of cameras (`frustum_display_size`) applied to the keys, never below what
it gives the dataset's own cameras, held while an operator runs, times the
panel's slider. A click hits any drawn line or axis.
The camera's own picture sits in a resizable corner, fills the view, or sits
beside it: then the pane's controls run the whole width and the view and the
picture share the row under them, a splitter between. In both full and split
views the picture steers the key at the playhead, made there if there is
none, with the viewport's own input (`held_nav_keys`, `drag_pans`,
`pressed_nav_mode` in NavCamera): right-drag slides, the wheel and WASD /
arrows / E/Q move, Ctrl+wheel zooms, and the button in its corner or
Alt+1..4 picks how a drag turns it -- the viewport's four modes, or
*Automatic*, which orbits an aimed key's point and turns a free one in place
-- and the speed. The gamepad steers the picture once the pointer was last
over it rather than over the view (`owns_gamepad`). One gesture steers one
key, followed by the playhead, even where constant speed moves its visit.
While playing or exporting the picture only shows; a press on it stops
playback and steers nothing until let go.

The hint for what the keys do sits over the view's bottom-left corner, beside
the corner picture on either side or above it: its length changes as an operator starts and
ends, which above the view moved the view.

## Depth of field

A frame with depth of field is the mean of pictures taken from points across
the lens's aperture (`lens_views`), all of which agree at the focus distance.
`FrameSpec::views` lists those cameras; `FrameRenderer` renders and composites
each as it would any frame and adds them up in linear light, so splats,
points, meshes, skies and transitions all blur, and hide each other in the
blur as they do in a photo. Colour is weighted by coverage, which keeps the
edges of a transparent output free of a dark rim. The cost is one render per
sample; a 3D transition also rewrites its splats for each.

- **Perspective** lenses shift their picture (`CameraState::shift`, the
  principal point) rather than turn, which keeps a whole plane sharp. With a
  strong distortion that is exact in the middle only.
- **Fisheye** and equisolid lenses turn to the focus point: sharp around the
  axis, a little less so toward the edge, where the aperture is seen aslant.
- Equirectangular and orthographic ones have no aperture and stay sharp.

The aperture is the 35 mm-equivalent focal length over the f-number, with
world units as metres. A model at another scale needs another f-number: twice
the size, half the number for the same blur.

The points lie on a golden-angle spiral, the same in every frame, so a video
does not shimmer. Each next one taken is the farthest from those before, so
any first few already spread over the aperture: the preview shows a frame once
8 are in, refines it in place while nothing changes, and starts on the next
one if something does. Points and meshes draw on the window's own thread, which
waits for the GPU after each view to keep to its share of a window frame.

**Focus** is either one point (`focus_distance`: its depth, or for a fisheye
its distance), picked on the model or in the camera's own picture, or an
autofocus on what the camera points at. The autofocus is known all along the
move before it is needed (`FocusTrack`): ten moments a second, each from a
32-pixel depth picture straight ahead (`surface_depth`). That is its median over
3 degrees of a splat model or 1 of a mesh. A cloud is seen through between its
points, so its points draw as 8-pixel discs over 3 degrees and the nearest
surface filling an eighth of the picture counts. Splat probes have a
`RenderWorker` of their own (`FrameRenderer::request_depth`), so no preview
frame waits for them; OpenGL draws the others (`PreviewRenderer::look_along`).
A click to focus takes the same probe, except on splats in the 3D view, which
read the pixel clicked.

The probes run coarse to fine, and an edit measures again only the moments
whose view it changed. A model moved, edited or read again has the whole move
measured again, the old focus standing until each answer is in. Smoothing is applied afterwards, so its slider costs nothing: a
median drops what crosses the view for less than half the smoothing time,
then a Gaussian of that width eases the rest, in dioptres, starting before the
change as a focus puller would. An export and `spirula render` wait until the
whole move is measured.

*Show what is sharp* replaces the blur in the preview by a tint, green before
the focus and blue behind it, from where the blur passes 1/1500 of the width
(0.024 mm on a full-frame sensor) to full at ten times that. Splats only.

## Transitions

A **shot** is a start time, a model (or nothing), how it arrives and how it
leaves. A project starts with one, the model on screen from the start, so
the list shows what is rendered before any shot is added; a file with none
reads as that one shot. How it arrives:

| | |
|---|---|
| cut, crossfade, dip through a colour | what every editor has |
| wipe (any direction, softness), iris | a moving mask in picture space |
| zoom blur | the old picture rushes past the camera, the new one arrives from far, both smeared radially |
| sweep (up or down, glow and its colour) | a level moves along *up*, one model on each side of it, the band at the cut lit |
| grow in | the new model's splats swell out of points while the old one fades |
| falling dust (fall, rise, blow away; turbulence) | the old model crumbles from one side, the new one settles out of the air |
| spiral in (turns, spread) | the old model spirals up and out, the new one swirls down into place |
| scatter (distance, randomness) | one bursts outward from the middle, the other gathers in |
| rain down (height, stagger) | the new model's elements drop into place with a small hop |
| dissolve (sparkle) | element by element, each at its own moment, with a pop |
| ripple (height, width) | a wave rolls out from the middle, swapping the models as it passes |

Each transition keeps two settings and a colour in its shot, reset to the
kind's own defaults when the kind changes (`transition_defaults`); files from
before the dips and wipes were one each read their colour and direction
across.

How a shot **leaves** is, by default, as the next one arrives: the next
shot's transition takes both at once, as above -- the last one stays to the
end. It can leave its own way
instead -- any transition but a dip, over its own time, starting an *offset*
after the next shot starts -- and then each model is drawn through its own
half on its own: before the next arrives (a negative offset leaves the
background between), overlapping it (a positive one keeps both on screen), or
exactly with it. `shot_mix` says, for any moment, which shot is arriving and
which leaving and how far each is; the frame and the timeline both read it.
A length the shots or the video have no room for is kept and plays cut short;
`transition_fit` tells the panel so.
The last shot's own way out ends *offset* after the video does, and may be a
dip: into its colour, held to the end -- the fade out. The first shot's dip
comes from its colour, since nothing is before it -- the fade in. So the
project-wide fades are the shots' now; a file from before them has its fades
turned into those two where the shots have none (`settle_shots`), and a fade
that cannot be is kept and shown until it is set to none.

A transition with nothing on its other side -- the first shot's, one into or
out of a gap, and every half of a way out of its own -- has the whole change
to itself. The 3D ones start where their half would and end where it would
(`fx_solo_time`), where before they waited through the half meant for the
other model, black for up to a third; the picture ones ease out rather than
in, so they are under way from the first frame.

The 3D ones (sweep on) move the models' own elements: one set of formulas in
`TransitionFx.h`, run on the host per splat (means, opacities and scales
rewritten in `before_render`, as the reveal effects are) and in the point and
mesh vertex shaders. They act on a scene measured robustly -- the per-axis
median of the elements, unweighted, and the 90th-percentile distance from it
past four median distances left out (`FrameRenderer::scene_core`) -- so a sky
or a floater far away does not stretch them. What they order by goes through
the elements' own quantiles, every 1/32 of them, unweighted
(`scene_quantiles`): the sweep's level, dust's and the spiral's order by
height, blowing dust's across, the ripple's front outward. Each moment then
passes as many elements, where a uniform sweep would race through the nearby
things and spend most of its time climbing into the sky.

Those with a way to go -- sweep, dust, spiral, rain, ripple -- go it *as the
camera sees it* or along the world's up (`Shot::camera`, per shot and per
way out; `RenderSession::fx_frame`). As the camera sees it, the frame is the
camera's at that moment: dust falls and rain drops down the screen and a
sweep climbs it, while a spiral turns and a ripple spreads about the view's
own axis, at the scene's depth -- round the middle of the picture, however it
is framed and wherever the camera stands. What the camera does not see is
not ordered (`FxView`: the quantiles are of the elements in the frame, when
there are enough of them), and the moves are as wide as the picture at the
scene's depth rather than the scene, so a long lens, or a camera inside the
scene, sees the change from its start. Dust, rain and the spiral default
to the camera; the sweep and the ripple to the world, where a level and a
wave over the ground look like what they are. Every one begins with the old
model exactly as it was and ends with the new one exactly as it is, outliers
included (`render_project_test`). Points take a random number of their own from their
index; a mesh's vertices take a smooth noise of where they are, since shared
vertices must move together, and a mesh fades by losing world-space grains.
Both layers are then drawn one over the other.

The timeline draws what `shot_mix` says, column by column: the shot arriving
rising from the bottom of the lane, the one leaving shrinking from the top,
the background between them. A shot's start, the end of its arrival, and the
start and end of its own way out all drag.

*Show each model in turn* splits the video into one shot per model -- points,
then splats, then meshes -- with the transition that suits each; shots can
then be reordered (models and transitions trade places, times stay). Fade in
and fade out are separate from the shots, as in an editor, and a photo has
none.

## Models

The model library keeps up to four models resident in the app. Larger
libraries load the active shot or transition pair as needed. Search ignores
letter case. Use Appearance to adjust the look, Replace in shot to change
the model, and Relink to locate a missing file.

The project lists its models by path and remembers which open pane each one
is (`_src_uid`); shots and looks name the project's list, the renderers the
panes that are open (`RenderSession::rt`). So the model shown in the viewport
can be any of them -- *Show* switches the viewport to it and *Edit* opens it in
the editor -- and the camera move crosses from one model's placement to the
other's, all of them taken to share the file frame. Closing the one shown
shows the next. Adding and closing models are steps in the history like any
other: going back to before one was added closes it, and back past a close
opens it again. In the editor, *Move the other open models with it* shows the
placement on every other pane too, so a render of them together stays lined
up; they go back when the editor is left without saving over the file.

Closing every model a project names, as going Home does, drops the project,
and the next render mode starts a new one.

## History

Every state the project has been in is kept (200 of them), named by what
changed between it and the one before -- found by comparing the two, so no
action has to name itself -- and listed under *History*, where a click goes
to any of them. A drag is one step, taken when it lets go.

## Output

A photo, a video, or a folder of numbered frames. Photos and frames are PNG,
PNG with transparency, or JPEG, written by `stb_image_write` on a few threads
(`FrameSink.cpp`). A video is an MP4 (H.264, H.265 or AV1), AV1 in WebM
(ffmpeg's alone; the GPU encoder writes MP4), or an animated GIF.
GIF is written here (`GifWriter.cpp`): a median-cut palette per frame, an 8x8
ordered dither that does not crawl between frames as error diffusion would,
and frames dropped where a delay would fall under 2/100 s, which players
stretch. An MP4 is raw RGB piped into an encoder process, chosen per size:

- **`spirula encode`** for H.264 and H.265 when the frame fits the device
  (`--probe` reports each codec's largest frame; NVIDIA's H.264 stops at
  4096). It is `src/video/`'s encoder, so it is **patent-gated**
  (`SS_ENABLE_PATENTED`, off by default), and a process of its own because it
  needs a Vulkan device beside the engine's. If it fails, the export starts
  again with ffmpeg.
- **ffmpeg** otherwise, and first for AV1: libx264 / libx265 / SVT-AV1 where
  it has them, a GPU encoder of its own next. The built-in AV1 predicts every
  P frame from its key frame (src/video/README.md, "Encode"), which is
  correct and about 2.5 times the size.
- Neither: frames and GIF still work, and the panel says why the rest does not.

A save or a render asks where with the folder and the name filled in --
`renders/` beside the model, made if it is not there yet, since a picker
handed a missing folder opens wherever it last was; and the project's own
name, or the model's past the names every run shares (`splat`,
`step-*.ckpt`, `sparse/0`), with the extension the output needs (Windows is
told it as the default extension). Quitting with a camera move unsaved asks:
save over its file, save it as, discard, or stay.

An equirectangular video is tagged as 360 (Spherical Video V1 and V2). Its
sizes are listed as 2:1, and the panel warns when a key's lens is
equirectangular and the size is not. *Render* with no file chosen asks for one,
gives it the extension the output needs, and then goes ahead; a file, or a
folder of frames, already there is replaced only after asking.

An export keeps the renderers busy: the next frame is asked for as soon as one
comes back, before that one is read back, handed to the encoder and the window
drawn, so the render of one overlaps the rest of the other. The splat worker's
raw path keeps its buffers between frames, skips the depth read back and turns
floats into bytes on every core. 1080p splats went from 22 to 68 frames a
second (RTX 5070, H.264 on the GPU).

The window keeps drawing meanwhile. An encoder slower than the renders used
to hold the GUI thread in the pipe's write, and the loop spent 35 ms of every
window frame waiting on the engine: the window drew at 11 frames a second
(95th percentile 225 ms, worst 371 ms) through a 1080p SVT-AV1 export. Now a
finished frame waits in the renderer while the encoder's queue is full
(`FrameSink::full`), the loop takes 12 ms a frame, and the encoder runs a
notch below the window (nice 10; below normal on Windows): 46 frames a
second (95th percentile 31 ms, worst 47 ms), the export as fast as before.
A finished render's message is green, as a finished dataset's is.

## The file

`<dataset>/renders/*.json` by default -- the dataset the run read, or the
folder beside the model when that already has a `renders/` -- with an
`autosave.json` written when the mode is left with a move nobody saved
(quietly on a switch to the editor, where the move is still in memory). The
format is `"format": "spirula-render"`. Ordinary projects use version 1.
Version 2 supports a timeline, a source library, or both. A timeline-only
file can still reference models by position. Library entries have stable
positive integer IDs. Shots and keyframe looks use `source_id` in preference
to the positional `source` when both are present.

Missing fields take their defaults. Known defaults and legacy
`motion.smooth` and `output.transparent` are safe to resave. Unknown fields
require a separate copy. Unsupported versions are rejected. Save suggests
a new name when upgrading a v1 project. Confirming replacement in Save As
can overwrite an existing file. Autosave can upgrade its own v1 recovery
file. Make a copy before using combined projects with an older build.

To check the upgrade on exit, open a v1 camera project, add a model to the
Library and go Home. Choose Save, then cancel the suggested v2 copy. The
editor should keep both models. Repeat and save the copy. Home should open
and the original v1 file should be unchanged.

### Key by key

`project_to_json` / `project_from_json` (`RenderProject.cpp`) are the
definition; this is what they read. Only `format` and `keyframes` are
needed. A name it does not know takes the default, and a number out of range
is clamped.

**Coordinates.** Positions are in the primary model's (`sources[0]`) own
file coordinates or, when `placement` is given, in the frame that placement
moved the model into; opening the project moves them back. A rotation is
camera-to-world as a quaternion `[w, x, y, z]` with OpenGL camera axes:
x right, y up, looking down -z.

| Key | Default | Meaning |
|---|---|---|
| `format` | (required) | `"spirula-render"` |
| `version` | `1` | `2` supports timeline settings and stable model IDs independently |
| `timeline` | absent | Optional v2 object with `length`, `fps`, `review` and `export` |
| `up` | `[0, 0, 1]` | Which way is up for `look_at` keys and the 3D transitions |
| `background` | `[0, 0, 0]` | RGB, 0..1: the colour backdrop, and what shows behind a model with no sky |
| `backdrop` | `"sky"` | `"sky"` or `"colour"`. Without it, black is `"sky"` and any other colour `"colour"` |
| `background_image` | none | With `"sky"`: an equirectangular PNG, JPEG, lossless WebP, HDR or EXR drawn in place of the models' skies (above). Empty draws each model's own sky, the picture `background.webp` holds |
| `background_axes` | from the file | `"y_up_to_z_up"`, `"z_up_to_y_up"` or `"unchanged"`: how the image's axes turn into the scene's (above) |
| `end` | `0` | A loop's end, in seconds; 0 is one average key spacing after the last key |
| `placement` | identity | Row-major 3x4 `[sR\|t]`: the editor placement the keys were laid out against |
| `keyframes` | `[]` | The camera's path (below) |
| `sources` | `[]` | The models; `[0]` is the primary one (below) |
| `shots` | `[]` | Which model is shown when; empty shows `sources[0]` throughout (below) |
| `output`, `motion`, `depth_of_field` | | Below |
| `fade_in`, `fade_out` | none | `{"colour": "none"\|"black"\|"white", "seconds": 1}` |

**Timeline.**

- `length` is a minimum duration in seconds (0 follows motion, maximum 86400).
- `fps` is the editing grid (1–240, or 0 to use Output FPS).
- `review` and `export` are independent [start, end] pairs in seconds for
  playback and rendered output. Full range stores [0, 0] and follows the
  first key through the project end.

**`keyframes[]`**, sorted by `time` on load. Video needs a positive time span.

| Key | Default | Meaning |
|---|---|---|
| `time` | `0` | Seconds |
| `position` | `[0, 0, 0]` | |
| `rotation` | `[1, 0, 0, 0]` | Normalized on load |
| `look_at` | | A point to aim at; replaces `rotation` (which is then worked out from `position`, `up` and `roll`) |
| `roll` | `0` | Degrees about the view axis, with `look_at` |
| `lens` | | This key's own lens. The first key always has one; between keys with one, the lens glides |
| `hold` | `false` | The camera comes to rest here instead of passing through |
| `looks` | | `[{"source": i, "style": {...}}]`: a model's style from this key on, mixed between keys |

**`lens`**

| Key | Default | Meaning |
|---|---|---|
| `projection` | `perspective` | `perspective`, `fisheye`, `equisolid`, `equirectangular`, `orthographic` |
| `focal` | `0.866` | fx / image width. Perspective: FOV = 2 atan(0.5 / focal), so 0.866 is 60 degrees across, and 35 mm-equivalent = 36 x focal |
| `ortho_distance` | `1` | Orthographic: the distance its view width is taken at, world units |
| `distortion` | `0` | 0 none, 1 OpenCV, 2 thin prism |
| `coefficients` | 8 zeros | That model's coefficients, in its order |

**`sources[]`**: `{"path": ..., "style": {...}}`. A splat `.ply`, a point
cloud or a mesh, kind by file. The CLI tries a relative path from the
current folder, then beside the project. Only models used by shots are required for export.
Without a shot track the first model is used. A background-only shot
needs no model. The CLI keeps the used models resident for up to four
listed sources and streams the active pair for larger libraries. In v2, an optional
`workspace_transform` stores a positive `scale`, a row-major nine-number
`rotation` and a three-number `translation`. The reader also accepts the
earlier 3×4 matrix. The transform places the model in the project frame.

| `style` key | Default | For |
|---|---|---|
| `points` | `circle` | Points: `square`, `circle`, `gaussian`, `sphere` |
| `point_px` | `3` | Points: pixels at 1080 lines |
| `subpixel` | `false` | Allow point sizes below one pixel |
| `splat_scale` | `1` | Splat size multiplier |
| `splat_opacity` | `1` | Splat opacity multiplier |
| `sphere_radius` | `0.004` | `sphere` points: share of the scene's size |
| `cameras` | `false` | A reconstruction's own cameras |
| `camera_scale` | `1` | Their size, times the automatic one: 0.1 to 10 |
| `camera_opacity` | `1` | Camera marker opacity in preview and export, from 0 (invisible) to 1 (opaque). Keep `cameras` on and keyframe this value to fade the markers. |
| `shade`, `flat`, `colour` | `true`, `false`, `true` | Meshes |
| `sh_degree` | `-1` | Splats: -1 is all the file has |
| `primitive` | automatic | Splats: a `--primitive` name, e.g. `3dgut` |

**`shots[]`**, sorted by `start`: from `start` on, `source` (an index into
`sources`, or -1 for the background alone) is shown, coming in by
`transition` over `duration` seconds.

| Key | Default | Meaning |
|---|---|---|
| `start` | `0` | Seconds |
| `source` | `0` | |
| `transition` | `cut` | `cut`, `crossfade`, `dip`, `wipe`, `iris`, `zoom`, and in 3D `sweep`, `grow`, `dust`, `spiral`, `scatter`, `rain`, `dissolve`, `ripple` |
| `duration` | `1` | Seconds |
| `params` | per transition | Two settings, below |
| `colour` | per transition | RGB 0..1: a dip's colour, a sweep's glow |
| `camera` | per transition | Move relative to the screen rather than the world's `up` |
| `exit` | | `{transition, duration, offset, params, colour, camera}`: leave its own way, `offset` seconds after the next shot starts (after the video's end, for the last shot) |

A `dip` may only end the last shot.

| Transition | `params[0]` | `params[1]` |
|---|---|---|
| `wipe` | direction, degrees (0) | softness (0.03) |
| `iris` | | softness (0.03) |
| `zoom` | strength (0.5) | |
| `sweep` | 1 down, 0 up (0) | glow (0.6) |
| `dust` | 0 fall, 1 rise, 2 blow away (0) | turbulence (0.5) |
| `spiral` | turns (1.25) | spread (1) |
| `scatter` | distance (1) | randomness (0.5) |
| `rain` | height (1.2) | stagger (0.7) |
| `dissolve` | sparkle (0.6) | |
| `ripple` | height (0.25) | width (0.3) |

**`output`**

| Key | Default | Meaning |
|---|---|---|
| `kind` | `video` | `video`, `frames` (a folder of images), `photo` |
| `width`, `height` | `1920`, `1080` | 16..16384; rounded to even for MP4 |
| `fps` | `30` | 1..240 |
| `codec` | `h264` | `h264`, `h265`, `av1` (MP4), `av1_webm`, `gif` |
| `quality` | `1` | 0 best, 1 standard, 2 smallest |
| `image_format` | `png` | Frames and photos: `png`, `png_alpha`, `jpeg` |
| `jpeg_quality` | `95` | 10..100 |
| `path` | | Where to write; the extension is made to fit `kind` and `codec`. From the CLI a relative path is from the current folder |

**`motion`**

| Key | Default | Meaning |
|---|---|---|
| `curve` | `spline` | `spline` (smooth through every key), `catmull_rom`, `linear` |
| `ease` | `true` | Start from rest and come to rest |
| `constant_speed` | `false` | The same speed all the way along |
| `loop` | `false` | Return to the first key; the video ends where it began |
| `tension` | `0` | `catmull_rom` only: 0 loose .. 1 a stop at every key |

**`depth_of_field`**

| Key | Default | Meaning |
|---|---|---|
| `on` | `false` | |
| `fstop` | `2.8` | f-number of the 35 mm-equivalent lens, world units as metres |
| `samples` | `32` | Views averaged into a frame, 1 to 256 |
| `mode` | `auto` | `auto`: what the camera points at; `point`: `point` |
| `point` | `[0, 0, 0]` | What stays sharp with `"point"`, world frame |
| `smooth` | `1` | Seconds a change of focus takes with `"auto"` |

### An example

A six-second orbit of a splat model, aimed at one point, at 720p:

```json
{
  "format": "spirula-render",
  "version": 1,
  "up": [0, -1, 0],
  "sources": [{"path": "splat_30000.ply"}],
  "output": {"kind": "video", "width": 1280, "height": 720, "fps": 30,
             "codec": "h264", "path": "orbit.mp4"},
  "fade_in": {"colour": "black", "seconds": 0.5},
  "keyframes": [
    {"time": 0, "position": [3.7, -0.6, 0.2], "look_at": [-0.3, 0.4, 0.2],
     "lens": {"projection": "perspective", "focal": 0.8}},
    {"time": 3, "position": [-0.3, -0.6, 4.2], "look_at": [-0.3, 0.4, 0.2]},
    {"time": 6, "position": [-4.3, -0.6, 0.2], "look_at": [-0.3, 0.4, 0.2], "hold": true}
  ]
}
```

To cut to a mesh and back, add it as a second source and say when each is
shown; the camera path stays the same:

```json
  "sources": [{"path": "splat_30000.ply"}, {"path": "mesh.obj"}],
  "shots": [
    {"start": 0, "source": 0},
    {"start": 2.5, "source": 1, "transition": "crossfade", "duration": 1},
    {"start": 4.5, "source": 0, "transition": "dust", "duration": 1.5, "params": [0, 0.5]}
  ]
```

The easiest way to find positions is to set a few keys in the GUI and save:
the saved file lists every key in this form.

## From the command line

`spirula render <project.json>` is mainly for projects generated outside
Spirula, by a script or another tool, in the format above; one saved by the
mode works too. It renders the way the mode's export does, through the same
`frame_spec` (`ShotFrames.cpp`), renderers, encoder choice and sinks
(`RenderOutput.cpp`): a CLI render and a GUI export of one project write the
same frames. The options override what the file says:

```
spirula render shot.json -o out.mp4 [--overwrite]
  --model PATH            the first model, instead of the one the file names
  --kind video|frames|photo, --size WxH, --fps N, --quality 0|1|2
  --codec h264|h265|av1|av1-webm|gif   (or av1_webm, as in the file;
                          a codec alone makes it a video)
  --time S                a photo's moment; the first key otherwise
  --ffmpeg EXE            which ffmpeg; `ffmpeg` on the PATH otherwise
```

Models are opened as a fresh GUI session opens them: in the file's own
coordinates, with no placement from the editor (keys laid out against a
`placement` are moved back by it), and a path that is not there is looked
for beside the project. Where no flag says otherwise, the `-o` extension
picks a photo or a video, the image format (`.jpg`, `.png`) and the
container (`.mp4`, `.webm`, `.gif`). An output that is already
there is replaced only with `--overwrite`. A frame that does not render
fails the whole render rather than leaving a broken frame in it; Ctrl+C
stops it, encoder probes included, and removes a half-written video. Exit
codes: 0 written, 1 failed, 2 a usage or project error, 130 stopped.

OpenGL composites the frames and draws points and meshes, so the command
needs a GL context. `HeadlessGl` makes one from a hidden GLFW window, which
needs a display: on a server, run it under `xvfb-run`. Everything draws into
FBOs and `glx::set_proc_loader` takes any loader, so a display-less EGL
context on Linux would be one more `HeadlessGl::create` path; Windows and
macOS have no desktop-GL EGL and keep the window.

## Testing

`render_project_test` covers the pure half: the path through its keys, holds,
eased ends, constant speed, C2 joins against Catmull-Rom's C1, closed loops
(a circle stays a circle within 1%, a looped full turn keeps turning through
the seam), rigid transforms of the path, aim and roll, the lens arithmetic,
JSON round trips including older files, moved-project copies, dataset lens
clustering, the lens glide between keys, when each key is passed at
constant speed, per-key looks and their JSON, the refit after a deletion (an
orbit missing a key comes back to within a third of its gap), transition
settings and the older names they replaced, a shot's way out and camera
setting in the file, the quantile lookups, every 3D transition starting and
ending exactly at rest, and with nothing on the other side starting at once
and still ending at rest, who is on screen when (`shot_mix`: crossfades, a
first shot arriving from nothing, leaving early, overlapping, cutting out,
the last shot's way out at the end), older fades becoming the shots', which
lenses want 3DGUT, the aperture's views agreeing over the focus plane and
spreading by the lens's blur disc off it, the autofocus's order, smoothing and
what an edit or a changed model measures again, the surface a probe settles on,
the flight fit (still ends trimmed, a stop kept as flown and dropped between,
the path followed within the tolerance, more detail keeping more keys), and a
GIF read back through a decoder of its own. The rest was
driven through the GUI automation surface ([gui-automation.md](gui-automation.md))
on a trained scene with a mesh: orbit loops, insertion, deletion, R, the
lens-aware gizmos, the three preview layouts, keys following a turned model,
3DGS against 3DGUT, shots and model removal, and H.264 at 4946x3286 through
ffmpeg, SVT-AV1, GIF and RGBA frames checked with ffprobe. `spirula encode`
was checked against the source by PSNR: H.264 40, H.265 39, AV1 39 dB.

To check *Space evenly*, open a two-second project, then a second project
with keys at 0, 6 and 12 seconds in the same session. The field should now
read 12 seconds. Enter 8 and apply. Check for keys at 0, 4 and 8 seconds,
then undo and redo. The field should follow the restored span each time.
