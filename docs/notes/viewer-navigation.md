# Viewer navigation defaults

`data/NavigationHint.h` classifies the input OpenGL camera poses for the
native preview, native training viewport, training browser client, and the
standalone WebGL viewer (through its WASM bridge). It chooses the mode and the
orbit centre when a dataset is first attached; both menus remain available.
A model without camera poses keeps the existing orbit default.

The classifier samples at most 2048 camera centres and optical axes, centred
and scaled by camera-position medians, and makes two decisions.

- **Orbit or fly**: `inward`, the mean cosine between each view and the way to
  the camera median, weighted by distance from it up to one capture radius.
  Orbit at 0.5 or more.
- **Which pivot**: the optical axes' intersection is fitted with eight
  iteratively reweighted least-squares passes, downweighting residuals above
  15% of the capture radius. `aimed` is the fraction of views within 40
  degrees of it. At 0.75 or more, with directional coherence below 0.96
  (squared mean direction of the aimed views), the capture orbits about that
  focus, and is an orbit even if `inward` alone would not make it one.
  Otherwise an orbit pivots on the camera median.

Measured on the public sets (inward / aimed):

| capture | inward | aimed | result |
|---|---|---|---|
| Mip-NeRF 360 bicycle, bonsai, counter, garden, kitchen, stump | 0.79-0.97 | 0.95-1.00 | orbit, focus |
| Mip-NeRF 360 room | 0.75 | 0.84 | orbit, focus |
| Tanks and Temples train / truck | 0.91 / 0.91 | 0.95 / 0.98 | orbit, focus |
| Deep Blending playroom | 0.46 | 0.31 | fly (boundary) |
| Deep Blending drjohnson | 0.19 | 0.19 | fly |

Room's views each frame a different part of the room, so they converge
loosely, but its focus lies a full capture radius below the camera median and
explains the views far better. A sculpture walk mixing phone photos with a
dual-fisheye rig scores aimed 0.74, because the rig's lens axes rarely point at
the subject. Its focus lies 0.06 capture radii from the camera median, so that
choice hardly matters. Random 70% subsets of the cameras never move room or train
across a threshold.

Object captures start in turntable (native/training browser) or trackball
(WebGL), centred on the camera focus or median as above. Other captures use first person
in the native GUI and free fly in the browser viewers. Both use wheel translation
that does not shrink as it approaches an orbit pivot.
The manual mode and centre selectors override the initial choice. A native
preview refreshed under the same key, such as the live SfM model, reapplies
the classification on every refresh. It keeps doing so until the user picks a
mode or centre, each separately. A change of centre, or a switch into orbit,
moves the pivot as choosing that centre from the menu would. A live model is
also renormalized on its own cameras at every snapshot and re-gauged at the
end, which moves the subject in the view's frame. When a refresh arrives in a
new frame, the camera and pivot move with the chosen centre, so the pivot stays
on the subject. The scale is not followed: a two-camera snapshot is framed by
its points and the next by its camera baseline, so the view distance would jump.

Orbit navigation displays a yellow focus ring for 450 ms after the pose
changes. These are client overlays, including in the training viewers, so
neither training kernels nor render requests need a focus-marker parameter.
Native saved views appear as purple wire frustums under the cameras toggle;
validation cameras are pink in the preview and training renderer. Saved-view
and training validation outlines are overlays, so they remain visible through
the scene. Evaluation images excluded by the dataset parser are not part of
that camera table.

## Up and speed

A splat model is in its run's training frame, whose +Z is seldom up, so
training records the parsers' up guess in the .ply header as
`comment spirula_up x y z` (the frame the file reads back in, before any
SuperSplat Y-up turn); the editor's moves and exports turn it with the model.
Turntable and first person turn about it, E/Q move along it, and trackball and
free fly turn about the view's own up, in all three viewers:

- The app takes it from the header, else from the run's dataset (as the video
  render does); a view still at home is re-framed about it.
- The training web viewer (`src/app/webviewer/viewer.html`) gets it in the
  normalized frame from `/scene`.
- The standalone viewer (`viewer/`) turns the model so it is +Z, as its +Z
  and +Y choices do, under Up: "As recorded", picked when the file has one.

In first person and free fly the pivot turns with the view, staying ahead at
its distance. Turning by mouse (or the app's navigation ball) scales with the
square root of the speed; moving scales with the speed. A middle-button drag
turns and a right-button or Shift drag pans everywhere. The standalone
viewer's keys, stick and first-person wheel move a quarter of the fit radius
a second at 1x, and its slider tops out at 4x.

`navigation_hint_test` covers arcs, hemispheres, outliers, outward cameras,
an inward ring that converges nowhere, scale/translation invariance, and
degenerate captures. Optional dataset path arguments report the mode and both
scores using the real parser without loading images.

## Staying in the view volume

The view volume is the grid Bubble (`data/GridBubble.h`). It is made for any model that
has a dataset, whenever wanted, by `spirula fit-volume` (below): a first one from the
parsed cameras, saved once beside the dataset as `init_bubble_grid.bin`, then one fitted
to the model. `view_volume`, off by default, has a training run do both; `run.json`
then names the first under `init_bubble_grid`.

The first one is the *valid volume*: the most the photos could show well if the space
were empty. It comes from the camera poses alone, never from points or a model, and has
no settings; everything that trims it, with assumptions that may depend on the scene,
belongs to the fit. A cell is rated by the photos whose frames hold it on a sightline within 20
degrees of level, faded with distance, in 24 azimuth sectors that each saturate:
the mean over the sectors, times how evenly they close around the cell. The cutoff
is the rating the lowest 5% of the photos have. In any column, what lies between
two parts belongs too, as photos taken at two heights leave a gap.

The box it is worked out in grows until no side cuts it, so it ends round, not flat, and
any photo left outside is wrapped in. It stays unclipped as other uses need it too, such
as anchoring sightlines to look at the backs of surfaces. A file whose `ground` is true
was cut at the ground, as they once were, and is built again; one without the field is
kept.

It is fitted to the trained model (`refine_grid_bubble`) and saved in
the run folder as `bubble_grid.bin`; the dataset's stays as built. Each photo's depth
is rendered twice, 128 pixels across: to the front of the first steep rise in
opacity, and to where 85% of the light has stopped. It stops at:

- dense cells, where more sightlines end than pass, the second depth deciding when
  it is well behind the first. Cells whose light is stopped by faint splats, with
  under 12% of it in splats over half opaque, stay open: a fountain's jets train to
  those, solid things to opaque ones;
- walls, indoors. A wall with windows, glass or poorly trained parts is mostly holes, so
  flat panels, upright or level, are found by RANSAC where sightlines end
  (`data/BubblePanels.h`) and closed over their holes. A panel most sightlines pass
  through to something beyond stays open: a doorway, or the mouth of a corridor. A wall is
  carried on to the floor and ceiling only where sightlines end or the dataset's points
  lie in it. The
  first Bubble is cut where only a wall's far side is left, then joined to any photo
  outside it. The search is random, so it is run seven times and the middle distance kept;
- tree crowns, outdoors: gaps under 6 cells between dense parts, where 40% of the
  sightlines have ended;
- poles up to 3 cells thick, gaps of 10 cells in them joined. Each gets a round tube
  about its centre line, 2 cells or more in radius, so the clearance is even however it
  leans and wherever its cells fall;
- the ground (`data/GroundLevels.h`), whether or not it is dense, as paving seen from
  above often is not. It is found from the photos and the dataset's points by tiles: the
  height below the photos most tiles have points at, each tile's lowest clear layer near
  it, then by RANSAC one tilt shared by up to five level surfaces, as walks and a basin's
  floor are. A tile with no ground of its own carries on the nearest one, or its own
  points' level where that is lower. `no_ground_plane` turns this off, for the rare
  scene with none, such as a steep slope. Its heights are those of the splats about the
  points' layer, and it lies over 90% of them. Smoothed over 4 cells except at steps of 0.7 or more, they go into the
  distances as they are, not rounded to cells, so an eye held at the floor glides;
- elsewhere the first one's edge, smoothed, where most of the open space is seen. It is
  first cut at the ground, or where it curves up carried down to it, measured or not, in every column where it starts no higher over it than the photos are.

It is indoors when walls hide half the horizon or more, seen from the photos' middle
heights. Of all that it keeps the spaces a ball of 1.5 cells fits in, and of those the
ones holding 2% of the photos or more. A run stopped before half its steps saves none.

A model cut after training, in this app or another, gets a new fit from
`spirula fit-volume <model> [--run <folder>]` or the viewer's File > **Refit
View Volume** (`app/VolumeFit.h`), which runs it as a child process. It starts
from the dataset's first volume, never from a fitted one, so dents left by
deleted splats go. The dataset and settings come from the run folder the model
is in, or the one named. The run's own model updates its `bubble_grid.bin`;
any other gets `<name>_bubble_grid.bin` beside it, which viewers prefer for
that model. Outside a run folder that file is in the model's own frame, as
viewers find no `scene_transform.json` there.

It refuses, writing nothing, in two cases:

- most photos are outside the first volume, so it was built for another
  alignment of the dataset;
- the model was moved, turned or scaled. Splats are looked up in the run's own
  model, within a hundredth of a camera spacing, and half must be there. The
  rendered depth must also agree with the dataset's points
  (`depth_agreement`), the only check when the run's model is gone. That one is
  coarse: one outdoor scene scored 63% in place, 55% turned by 3 degrees, 31%
  scaled by 1.2 and 4% turned by 90, against a limit of 35%.

Either file is a line of JSON (format, version, grid shape, origin, axes,
cell, step, up, ground; dataset frame) then a signed byte of distance to the boundary
per cell, negative inside. The dataset frame is that of the poses and points
as its files give them, before training centres, turns or scales them. The
rows of `axes` are the grid's directions, the third up, and `origin` is
measured along them: cell (i, j, k) is centred at axes^T * (origin + cell * (i
+ 0.5, j + 0.5, k + 0.5)), k fastest in the file.

A splat model with a volume gets a **stay in view volume** checkbox in all
three viewers: the app (under Navigation, from the run folder's file, else the
dataset's), the training web viewer (`/volume`, placed by `/scene`'s
`volume_from`; always the first volume) and the standalone viewer (with a
model's folder, the fitted one before the first; as `&bubbles=<url>`, or
dropped on a loaded model, placed by the run's `scene_transform.json`; its up
stands in for one the model lacks). Point clouds, meshes, dataset previews and
the training viewport never offer it.

With a volume, each viewer's Center menu gains **view volume center**, the
mean of the inside cells, and picks it; a view still at home is framed about
it.

While it is on, travel by keys, stick, pan or wheel is checked along its
whole path every half cell (`sweep_in_grid`): it stops where it would first
leave and slides along the boundary, so no thin part is passed however fast
the move. Within 0.4 s of the boundary at its speed, its approach slows
gradually (`brake_in_grid`), so it stops rather than glances off; a
first-person wheel step plays out over the next frames to brake the same
way. A view set outright (home, a photo's view, a recentre) is only pushed
back down the distance's gradient (`keep_in_grid`), or to the nearest inside
cell where the stored distance has run out. In turntable and trackball the
eye alone moves and turns back to the pivot, keeping its roll; in first
person and free fly the pivot moves with it, so turning in place is never
blocked. An orthographic view is left alone.
