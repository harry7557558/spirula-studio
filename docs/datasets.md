# Datasets

## Supported layouts

Three formats, auto-detected in this order: **Nerfstudio**, then **COLMAP**,
then **Metashape**.

The native parsers (`src/data/parsers/*Parser.cpp`) are the one
implementation, shared by the CLI trainer, the GUI and the WASM viewer.

| format | inputs | parser |
|---|---|---|
| COLMAP | `cameras`/`images`, and `points3D` if there is one, in `.bin` or `.txt` | `ColmapParser.cpp` |
| Nerfstudio | `transforms.json`, and a PLY point cloud if there is one | `NerfstudioParser.cpp` (PLY reader lives here) |
| Metashape | camera-export `.xml`, a `.ply` if there is one, optionally a `.psx` project for filename disambiguation; or a `.psx` project alone | `MetashapeParser.cpp` (XML via `app/Xml.h`, zips via `external/miniz`) |

The point cloud is optional in every format: a dataset without one, or with an
empty one, parses to poses alone and the trainer seeds it at random (below).

A Metashape `.psx` with no camera-export `.xml` beside it is read directly:
the active chunk's sensors, components and camera poses from
`<name>.files/.../chunk.zip`, photo paths from the first frame's `frame.zip`,
and the chosen component's tie points (coloured by track) from its
`point_cloud.zip` as the seed cloud. The project has to be saved after
*Align Photos*; one that never was fails with "no camera ... is aligned". When
the folder holds several `.xml` or `.psx` files the parser will not guess:
name one with `--metashape-xml` / `--metashape-psx` (the GUI's *Metashape
project file* under All Options).

An E57 laser scan is not read in place: it is written out once as a Nerfstudio
dataset (below, "E57 laser scans"), which then opens like any other.

Default subdirectory names: `images/`, `masks/`, `depths/`, `normals/`.
For COLMAP, Spirula first tries the immediate children of `sparse/` and
`colmap/sparse/`, ranked together by registered image count (most first).
For `images.txt` without a count header, the count is estimated by halving
the number of nonempty data rows. This can underestimate the count when
some observation rows are empty. Ties go to the lexicographically first
relative path. Spirula takes the first folder with both camera and image
tables. If no ranked child matches, it tries `sparse/0`, `colmap/sparse/0`,
`sparse`, `colmap`, then the dataset root.

Use `--colmap-recon-dir sparse/0` to limit COLMAP detection to `sparse/0`
(relative to the dataset root) and normally read it even if a sibling ranks
higher. If `--seed-pointcloud` resolves to a COLMAP model directory, the
parser reads that model's camera poses instead. A seed PLY replaces only
the points.

An image name in `images.txt` / `images.bin` is relative to the image folder,
as COLMAP writes it; a name relative to the dataset instead
(`images/frame_000001.png`, which some exporters write) is accepted when that
is where the file is. Masks, depths and normals are then looked up by the
name relative to the image folder, as always.

### Nerfstudio per-frame maps

In `transforms.json`, `mask_path`, `depth_file_path` and `normal_file_path`
override the lookup independently for each frame and map. Use nonempty paths
relative to the dataset root (the folder containing `transforms.json`), not
relative to `images/` or the map folders.

```json
{
  "camera_model": "PINHOLE", "w": 640, "h": 480,
  "fl_x": 500, "fl_y": 500, "cx": 320, "cy": 240,
  "frames": [
    {
      "file_path": "images/frame_01.png",
      "mask_path": "aux/subject.png",
      "depth_file_path": "aux/z-first.png",
      "normal_file_path": "aux/normals-first.png",
      "transform_matrix": [[1,0,0,0],[0,1,0,0],[0,0,1,0],[0,0,0,1]]
    },
    {
      "file_path": "images/frame_02.png",
      "transform_matrix": [[1,0,0,1],[0,1,0,0],[0,0,1,0],[0,0,0,1]]
    },
    {
      "file_path": "images/frame_03.png",
      "depth_file_path": "aux/z-third.png",
      "transform_matrix": [[1,0,0,2],[0,1,0,0],[0,0,1,0],[0,0,0,1]]
    }
  ]
}
```

For an omitted key, Spirula looks in `masks/`, `depths/` or `normals/` by
the image name relative to `images/` (or relative to the dataset root for
images elsewhere in the dataset). For example, with these files present:

| Frame | Mask | Depth | Normal |
|---|---|---|---|
| `frame_01.png` | `aux/subject.png` | `aux/z-first.png` | `aux/normals-first.png` |
| `frame_02.png` | `masks/frame_02.png` | `depths/frame_02.png` | `normals/frame_02.png` |
| `frame_03.png` | `masks/frame_03.png` | `aux/z-third.png` | `normals/frame_03.png` |

An explicit path wins even if a conventional file exists or the named file
is missing. Omit the key, rather than setting it to an empty string, to use
conventional lookup. If that lookup finds no file, the frame has no map of
that type.

### Adding maps to a finished dataset

A finished dataset -- any of the layouts above, a COLMAP model sitting at its
root included -- is an input like any other on the GUI's dataset screen: its
model is reused, and the run only adds what was asked for (masks, depth and
normals). `spirula geometry <dataset>` does the depth-and-normal half from the
command line. Both write `depths/` and `normals/` beside `images/`, where the
parsers already look, and touch nothing else. When a dataset has them, the
trainer's Basic Options shows **Use dataset depth maps** (off by default; on
sets `depth_supervision_weight` to the preset's value, or 0.05) and **Use
dataset normal maps** (on by default); unticking zeroes the weight.

Which network makes them is `--model`: Spirula geometry (the default, base,
~0.2 s an image and a 156 MB download, or small, 46 MB; it reads fisheye and
distorted frames as they are, where the others see undistorted or split faces),
MoGe-2 (~0.4 s), Metric3D v2, or Marigold v2, whose detail is the finest by a
margin and which takes seconds an image and an 11 GB install built from 45 GB
streamed once (`spirula geometry --install marigold-v2`, or the GUI's download
button). `src/marigold/README.md` and `src/ssnet/README.md` have their numbers.

### Primary GPU and Additional GPUs

Dataset settings use **Primary GPU** for reconstruction, training and previews.
Its **Auto** choice prefers usable discrete GPUs over integrated GPUs, then the
GPU with the most memory. Between identical GPUs it takes the one other programs
use less memory on, measured when the application first lists its GPUs (on
Windows the adapter's dedicated memory in use, as Task Manager shows it;
elsewhere the `VK_EXT_memory_budget` budget). A difference under 256 MiB counts
as a tie, so idle cards keep their usual order. The primary choice freezes at
the first GPU operation in a session; changing it afterwards requires
restarting the application.

**Additional GPUs** shares masking and depth & normals across the primary and
selected extra GPUs, with one isolated process per GPU. **Auto** (the default)
adds all other supported GPUs of the best kind present: discrete if available,
otherwise integrated. Choose **None** for in-process serial inference on the
primary, or select individual GPUs. With no extra GPU selected, inference is
also serial. Reconstruction, training and previews stay on the primary GPU.
Only usable discrete and integrated GPUs with UUIDs support workers.
The additional selection is saved locally in `gui.conf` as `additional_gpus`;
portable dataset presets do not carry it.

`SS_WORKERS_PER_GPU` opts into multiple isolated inference processes per
selected GPU. It must be an integer >= 1 and defaults to 1.
The GUI's **Workers per GPU** control offers 1–4. Until you change it, the GUI
follows the environment variable. Changing it saves your choice in `gui.conf`,
not in portable dataset presets, and overrides the environment variable.
For example, `SS_WORKERS_PER_GPU=2` runs two mask workers and two geometry workers per
selected GPU, in their respective stages. With **None** or no extra GPU
available, it instead runs two workers on the primary GPU. Each process
loads its own models; the shared host-memory admission budget does not grow,
and this setting does not impose a VRAM cap. Tracking sequences remain owned
by one worker, so a single sequence cannot use all requested processes.
On two Radeon AI PRO R9700s, two geometry workers per GPU cut MoGe-2 L normals
on 200 full-resolution 360° frames from 190 s to 169 s (11%), with identical
outputs and twice the peak host commit (11.1 GB against 5.5 GB). On one R9700,
the same 200-frame workload took 340 s with one worker and 270 s with two
(20.5% faster; medians of three runs). Outputs were byte-identical, with peak
host commit rising from 3.02 GB to 5.87 GB. These gains are workload-specific;
the default stays 1 because nothing checks that a second model fits in VRAM.

Workers share a host-memory admission budget of half the RAM available to the
process (respecting Linux cgroup limits), with a minimum of 4 GiB. This is not a
per-process allowance, a strict runtime RAM cap or a VRAM limit. Model
residency, tasks and geometry warp plans are charged against it. Geometry
sizes its worker pool from images still needing outputs. If the default budget
cannot fit their model, warp and task reservations, it runs serially on the
primary GPU and logs why. An explicit `--worker-memory-mb` that does not fit
is an error. Fully complete geometry runs reuse their outputs without loading
the model. A worker decodes
its next image while the current one runs, and encodes finished outputs on a
`WriterPool` before the parent accepts them in completion order. Independent
images go to workers in pairs; a tracked sequence stays one task, in frame
order. Each worker's CPU loops and writers use
`max(1, hardware_threads / workers)` threads. A mask
task reserves two frames of the budget, a tracked sequence's included, and the
step fails when that does not fit; a geometry pair that exceeds one worker's
share of the task budget is sent as two single images.

The geometry CLI can explicitly select worker UUIDs and override the shared
budget: `spirula geometry <dataset> --worker-devices <uuid,...> --worker-memory-mb 8192`.
The list includes every worker GPU, including the primary when desired; an
empty list uses serial inference unless `SS_WORKERS_PER_GPU` is greater than 1,
in which case it uses that many workers on the resolved primary GPU.
Obtain UUIDs with `spirula sam devices`.
Geometry output ownership, reuse and `--overwrite` rules are unchanged.
`spirula sam track --worker-devices <uuid,...>` takes the same list, with the
same `SS_WORKERS_PER_GPU` fallback, and runs the dataset screen's masking loop
(`app/MaskFrames.h`). Its masks match the in-process run byte for byte.

### Reusing generated frames and geometry

The GUI records the sources that made a workspace's frames, not just their
paths. Replacing a video or an imported photo in place, changing the photo
inventory, or editing a file-backed video LUT invalidates frame reuse.
Runners compare each file's name, size and modification time before planning
and again during preparation (after transfer for **Move** photo imports,
before final frame completion otherwise). They never reread the source, so a
replacement with the exact same size and timestamp goes unnoticed. Existing
external-source frames without matching identities also need an explicit
rebuild. **Keep them, run the rest** cannot bypass this guard:
confirm **Redo them** on the dataset screen or choose a fresh workspace.
Dataset images and photographs read in place are already the frames and are
exempt from this external-source identity check. See
[dataset reruns](notes/dataset-rerun.md#frame-source-identity) for details.

When `spirula geometry` runs, it reuses a depth or normal map only if the
map's sibling `<map filename>.geometry-complete` marker matches the request
and its SHA-256 checksum matches the map. The request binds source image
content, camera/face planning, model and inference options, colour/exposure,
and output kind/encoding. Source images are hashed only when their size or
modification time changed since the last run (`.spirula-geometry-hashes`).
Missing or empty maps and stale or damaged marked maps are regenerated; depth
and normals are checked independently.

**Nonempty outputs without a recognized completion marker are preserved,
not silently adopted or replaced.** This includes older generated maps.
To replace them intentionally, run:

```sh
spirula geometry <dataset> --overwrite
```

The GUI's geometry overwrite option also permits replacement. Keep markers
with their maps when copying a dataset. The GUI plan's step-level reuse
decision still uses the dataset record; per-map validation occurs when the
geometry tool actually runs. See
[completion and overwrite rules](notes/dataset-rerun.md#depth-and-normal-map-completion).


## Masks

A training image's mask comes from up to two places:

- **a mask file**, found in `masks/` by the image's name (`frame.png`,
  `frame.jpg.png`, `frame_mask.png`) or set by Nerfstudio's per-frame
  [`mask_path`](#nerfstudio-per-frame-maps). White keeps the image;
  `flip_mask` swaps that for files that paint what to remove;
- **the image's own alpha channel**, for an RGBA (or gray + alpha) image whose
  alpha is not opaque everywhere -- a render or a cut-out with a transparent
  background. PNG, TIFF and EXR (its `A` channel) alike. Opaque from 128 up
  (0.5 for an EXR), the gate the dataset screen's JPEG conversion uses when it
  turns alpha into a mask file. `spirula sfm` reads the same alpha when it
  finds features, so a cut-out's background gets no keypoints either.

With both, a pixel is kept only where both keep it, and `flip_mask` applies
to the file alone: alpha always means "transparent is not the subject". The two
are ANDed at whichever size is finer -- the image's training size or the mask
file's -- with the alpha area-resampled before the gate, and
`mask_boundary_offset` then moves the edge of the result. A mask file whose
aspect ratio differs from its image's is stretched onto it with a warning.
`load_masks` off ignores both.

Against a constant background (`background_mode` `black` or `color`), a cut-out image's
colour is also composited onto `background_color` by its alpha as it is
decoded (an EXR's colour is premultiplied, so the background fills only what
its alpha leaves): a transparent pixel's ground truth is the background it is
rendered on, which is what eval scores a render against over the whole frame,
what the Images tab shows, and what a soft edge renders as. A `skybox` has no
one colour to composite onto, and the image keeps the stored one.

What a masked-out pixel means is `apply_loss_for_mask` (the GUI's Mask mode):
ignored ("Ignore distractors") or trained as empty space ("Cut out
background"). Left unset it resolves per dataset: cut out when the only masks
are the images' alpha; ignore otherwise. An explicit policy retains precedence. `config.json` records the
resolved value. The dense panel and trainer use the same Mask mode control;
Don't use masks disables both alpha and sidecar masks.
A training image whose mask, once decoded, keeps no pixel at all has nothing
to train on and reads as a PSNR of 0; the trainer names the first three it
decodes and logs the total when training ends. Cut out never counts as empty.

Which files carry alpha is read from their headers, then settled by decoding
the first, middle and last of them: an RGBA export that is opaque everywhere is
no mask. Training decodes each such image twice, once for its colour and once
for its alpha.

A dataset the GUI built writes `masks/` in the `segment_and_ignore`
convention: 0 for what the mask prompt matched, 128 for what its "Hide from
the reconstruction only" prompt matched (the sky, in the 360-camera preset,
whose Spirula mask base model also removes what lies outside the lens), 255
elsewhere. SfM, COLMAP (through a binary copy) and dense
matching drop the 128 band whatever else they keep; `spirula sfm
--mask-segment-only` drops nothing else. Training reads 128 as keep, and so
still learns the sky, unless `--mask-mode segment_and_ignore` trains it as
empty space. In that mode, sidecar bytes 0–127 mean ignore, 128–250 mean
segment and 251–255 mean keep. `mask_boundary_offset` moves only the edges of
ignore there; where segment meets keep, the edge stays put. Binary mask modes
treat every nonzero sidecar byte as keep before applying `flip_mask`. Older
datasets may carry a `feature_masks/` that nothing reads.

A segment is trained as empty space, and what shows through it is the
background (`background_mode`: `black`, `color` or `skybox`).
`preserve_background` decides whether its colour is supervised too, which is
what trains a skybox on the sky. Left unset it is on only with a skybox, in
`segment` and `segment_and_ignore` alike. `black` and `color` cannot learn, so
forcing it on there only pulls splats into the segment against its empty
target; with it off, masked eval leaves segments out. It does nothing in `ignore` mode. Ground-truth depth
and normals are never read on a segment.
`background_transparency_suppression` (`noise`, `pseudorandom`, `random`) draws
a background that changes every step behind everything else -- kept and
ignored pixels -- so half-transparent splats cost more; a segment keeps
`background_mode`. `pseudorandom` suppresses harder than `noise`, `random`
more gently. In `ignore` mode or with masks off nothing is a segment, so the
draw would hide a `color` or `skybox` everywhere: there the draw is ignored,
with a warning in the log, and the GUI hides the option. With `black` it always
applies. Under a draw with segments, `color` and `black` train alike unless
`preserve_background` is on or images carry alpha, which is composited onto the
color; a `skybox` still trains on the segments. The viewer has no mask: `rgb`
shows the draw as flat grey, or `background_mode` when the run trains segments,
and `rgb_raw` the step's draw.

The decoded mask is a byte of flags per pixel: bit 0 says the colour is
supervised, bit 1 that the pixel is a segment. So 0 is ignored, 1 kept, 2 a
segment and 3 a segment whose background trains. In `segment` mode a binary
mask's 0 decodes as 2. Only kept pixels feed the densification score map, so
an ignored pixel or a segment scores zero even when its colour trains.

## Seed points

`seed_pointcloud` replaces the dataset's seed cloud with an external ordinary
PLY (ASCII or binary little-endian), for example a registered LiDAR cloud.
It requires `x`, `y`, `z`, `red`, `green`, `blue`; coordinates must be finite
and the cloud nonempty. Integer RGB is 0–255; floating RGB is 0–1.
Relative paths resolve from the dataset directory; absolute paths also work.
The CLI flag is `--seed-pointcloud lidar.ply`. Left empty, it picks the
dataset's newest dense cloud (any point-cloud PLY under `dense/`, [dense.md](dense.md)) when
there is one; `sparse` always keeps the format's own cloud. In the GUI, Basic
Options shows a **Starting points** choice only when the dataset has a dense
cloud, was aligned to a laser scan, or a seed is already set: **Dense cloud**,
**Sparse points** or **Other PLY file** with a file picker. A dataset aligned
to a scan shows **LiDAR points** (the scan's, which its model holds) and
**SfM points** (the reconstruction's own, kept as `lidar/sfm_points.ply`)
instead of Sparse points. Otherwise the flag is under All Options. Switching built-in training presets preserves
this selection, and the GUI warns when resume, a Gaussian PLY or random
initialization bypasses it.

The external cloud replaces, rather than appends to, the format's own cloud.
It must already align with the cameras in the source dataset coordinate frame
(for Nerfstudio, before undoing `applied_transform`). It passes through the
same centering, scaling and region filtering as the native cloud, including
when the evaluation camera subset is parsed. Camera files and sparse points
on disk are not modified. This path is saved in training presets and config.json.

`init_ply` remains the entry for an already-trained Gaussian PLY.
With `init_ply`, the seed cloud contributes only if `init_ply_add_points` is
enabled; resume restores checkpoint splats instead. `random_init=always`
still replaces the selected cloud with random points. Leave `seed_pointcloud`
empty on a dataset without a dense cloud, or set it to `sparse`, to keep the
format's existing behavior.

The splats start from the dataset's point cloud. `random_init` decides when
they start from points drawn at random around the cameras instead: `auto` (the
default) when the dataset has no point cloud or an empty one, `always` in place
of whatever it has, `never` not at all -- a dataset without points is then an
error, as it was before the option existed. `src/data/RandomPoints.h` draws
them, `TrainerSession::load_dataset()` puts them in `ds.points`, so the GUI's
preview shows the cloud that will be used and `seed_splats()` treats it like
any other.

- **How many:** `random_init_fraction` of `cap_max` (0.1: 100k of 1M).
- **Colour:** uniform random 8-bit RGB, which then goes through the same
  seed-colour conversion (`point_color_*` to `splat_color_*`) a
  reconstruction's colours do.
- **Centre** (`random_init_center`): the median, focus or mean of the camera
  positions -- `dsparse::scene_center`, the modes `--scene-center` uses -- or
  the origin of the training frame.
- **Spread:** the cameras' second moment about that centre, `M = mean(d dT)`,
  gives the principal axes. Along each, `random_init_spread` takes the mean of
  the squared projections (the eigenvalues of M) or their median, which
  ignores a few far-off cameras; the isotropic variance is a third of the mean
  or median squared distance. `random_init_std` multiplies every standard
  deviation, so below 1 packs the cloud inside the camera positions (an object
  they circle) and above 1 spreads it past them (a room they stand in).
- **Shape** (`random_init_distribution`): `isotropic-gaussian`,
  `anisotropic-gaussian` along those axes, or a uniform `ellipsoid` or oriented
  `box`, sized so their covariance is the anisotropic Gaussian's (semi-axes
  `sqrt(5)` and half-extents `sqrt(3)` standard deviations). Cameras that all
  sit at one height have no vertical spread, and every shape but the isotropic
  one comes out flat.

The draw is seeded, so the same settings give the same cloud. Cameras that do
not spread about the centre at all -- one camera, or `origin` placed exactly on
a lone one -- are an error rather than a cloud of zero size. The log line
`Seed points drawn at random` gives the count, shape, centre and the three
standard deviations it used.

## Camera models

Perspective (with full radial / tangential / thin-prism distortion),
equidistant and equisolid fisheye (including >180° FOV as produced by 360
cameras), and equirectangular/spherical. See `src/core/CameraModel.h` — it is
plain C++17 with no CUDA dependency, which is why the WASM viewer can reuse
it.

COLMAP writes 18 camera models and `ColmapParser.cpp` accepts every one.
`EQUIRECTANGULAR` (id 17) is the spherical one: its params are `(w, h)`
rather than a calibration, because the image *is* the calibration. It reaches
the same `CameraModelType::EQUIRECTANGULAR` as a Metashape `spherical` sensor,
with the same convention — +Z forward at the image centre, azimuth wrapping at
the left/right edge — so the two formats describe an identical camera and
`bake_post_split` treats them identically. Note the engine's canonical panorama
intrinsics assume a 2:1 (360°×180°) image; the parser warns when one is not.

## Lens distortion tiers

Distortion is a separate axis from the camera model, and a COMPILE-TIME one:
a template argument in CUDA, a `kDistortion` specialization constant on Vulkan.
The three tiers, cheapest first, are `None`, `OpenCV` (`k1 k2 p1 p2`) and
`ThinPrism` (`k1 k2 k3 k4 p1 p2 sx1 sy1`, COLMAP's `THIN_PRISM_FISHEYE`).
A slot index does NOT mean the same thing across tiers. `core/CameraModel.h`
is the one definition; `shaders/projection_utils.slang` is the one
implementation, generic over an `ICameraDistortion`.

There is deliberately **no rational tier**. OpenCV's 8-coefficient rational
lens (COLMAP `FULL_OPENCV`, where `k4..k6` divide) has a pole wherever its
denominator crosses zero, and twelve weakly-constrained parameters with it: a
93-image COLMAP run on that model diverged to `fy = 3.4 fx`, and `spirula sfm`
resets its runaway coefficients. Compiling it also cost one of eleven (model,
tier) pairs -- 29 of the 318 generated CUDA instantiation units, all on the
perspective arm. So it is handled like the other unrepresentable models:
fitted onto `ThinPrism` and re-distorted. A `FULL_OPENCV` camera whose
`k4..k6` are all zero is a plain polynomial and is read straight into
`ThinPrism`, with no fit and no resampling.

The parser picks the CHEAPEST tier that represents the source camera exactly,
so a PINHOLE dataset costs no distortion registers at all
(`camera_distortion_demote`). Only ten (model, tier) pairs are compiled —
EQUIRECTANGULAR carries no distortion.
`camera_distortion_is_compiled()` is that list, and it must stay in step with
`kCameraVariants` in `tools/codegen/generate_kernel_instantiation.py`,
`SS_FOR_EACH_CAMERA_VARIANT` in `src/kernels/projection/CameraVariants.cuh`
and the export list in `shaders/primitive_3dgs.slang`.

A `transforms.json` is ambiguous about what `k4` means -- OpenCV's first
rational DENOMINATOR term, or Kannala-Brandt's / Metashape's fourth RADIAL one.
An explicit `camera_distortion` key settles it (`MetashapeParser` always writes
one); failing that, a fisheye camera is Kannala-Brandt, `k5`/`k6` mean rational
on their own, and the mere PRESENCE of `b1`/`b2`/`sx1`/`sy1` -- keys a rational
camera never carries -- makes `k4` radial. That last rule is what a
Metashape-converted `transforms.json` needs: reading its `k4` as a denominator
is a different lens, not a small error.

`FULL_OPENCV`, `FOV`, `SIMPLE_DIVISION`, `DIVISION`, `EUCM` and
`RAD_TAN_THIN_PRISM_FISHEYE` have no exact tier, and neither does a Metashape
sensor skew (`b2`), which is an off-diagonal pixel term where every tier's
pixel map is diagonal. They are fitted onto a (model, `ThinPrism`) pair by
near-minimax regression (`data/DistortionFit.h`).

`fit_camera_auto` chooses the camera model from the source's MEASURED field of
view, not from its name: a COLMAP `FOV` lens is perspective at omega 0.3 and a
180-degree fisheye at omega 0.87, and forcing the second onto a pinhole target
puts `tan(85 deg) = 11.4` into a degree-8 polynomial and fails. It then walks a
coefficient ladder (all eight, no thin prism, no `k3`/`k4`, ..., none) until the
fitted distortion is invertible everywhere sampled. **It never fails**: a
dataset that took hours to reconstruct must not refuse to load over a lens
model, so the worst case is a plain fisheye and a warning, not an exception.

A fit closer than `dsfit::kExactFitPx` (0.1 px) is left alone -- the fitted
camera already reproduces the source to better than bilinear resampling can
resolve, so re-distorting would only cost VRAM and blur. In practice that
covers `FOV`, both division models, `EUCM` and a mild `FULL_OPENCV`;
`RAD_TAN_THIN_PRISM_FISHEYE` and a real `b2` do not reach it. When it is not reached, the source model goes into
`ParsedDataset::redistort`, which makes `bake_post_split` set `any_warp` even at
K = 1 so the images route through the warp path's staging and get resampled.

The resampling reads the TRUE source projection (`shaders/camera_source.slang`,
the one place those models live on device; `data/SourceCamera.h` is the host
mirror, and the two must agree exactly) rather than the fit -- going through the
fit would be a no-op. Source model ids 0..17 are COLMAP's own `CameraModelId`
values with COLMAP's parameter array verbatim; ours start at 1000 so COLMAP can
keep appending to its enum.

### The skewed source camera

Model 1000, `srccam::kSkewed`, is the one source model that is not a COLMAP
model: any supported camera plus a sensor skew. Its parameter layout, which
`NerfstudioParser` writes and both mirrors read, is

| slot | meaning |
|---|---|
| `p[0..3]` | `fx fy cx cy` (Metashape's `b1` already folded into `fx`) |
| `p[4]` | skew — pixels of `u` per unit distorted `y` |
| `p[5..12]` | coefficients: `ThinPrism` slot order, or `k1..k6 p1 p2` when `p[14]` is set |
| `p[13]` | base camera: 0 perspective, 1 fisheye, 2 equisolid |
| `p[14]` | 0 = polynomial radial, 1 = rational radial (`k4..k6` divide) |

The polynomial radial and the two fisheye mappings repeat `DistThinPrism` /
`fisheye_proj` / `equisolid_proj` in `shaders/projection_utils.slang`; a change
there has to be made here too. The rational radial lives only in this model and
in `source_project_full_opencv`, since no tier carries it.

A source model is sampled only where its image still grows outward as the ray
tilts off axis. Past that it has folded -- at the lens border for a polynomial
fisheye, well inside the frame for the division and unified models -- and two
directions share a pixel, so a warped face would be ringed by a mirrored copy
of the image instead of ending at the lens. Those rays are dropped, and the
synthesized FOV mask drops them by the same test. The fit domain stops earlier
still, where the radial rate falls below a quarter of its on-axis value: at the
fold itself no fitted distortion is invertible, so the coefficient ladder would
degrade a camera the tier otherwise reproduces to a fraction of a pixel.

Two paths, both gathering per destination pixel:

- **K = 1** (`kernels/pixelwise/ImageRedistort.cu`): destination pixel ->
  ray through the fitted camera -> source pixel. The fit leaves the pose alone,
  so a destination pixel and its source pixel are the SAME ray: depth (linear or
  ray) and camera-frame normals transfer unchanged and only the sampling
  coordinate moves. None of GtDepthNormalWarp.cu's point-space handling applies.
- **K > 1** (warp_to_pinhole): the face ray projects STRAIGHT through
  the source camera, so the fitted camera is never materialized and the two
  passes cost one kernel and no intermediate image. `RayToPixel<D, kFromSource>`
  is the seam; `kFromSource` is a template argument (a specialization constant
  on Vulkan) so an ordinary dataset pays neither the branch nor the 16 registers
  the source parameters occupy.

## Two-stage parse

1. **`parse_dataset`** → `ParsedDataset`: per-**input** cameras in the source
   dataset frame, translated by `scene_center`. A normalized-frame similarity
   supplies `train_frame_scale` and the viewer remapping.
2. **`bake_post_split`** (`data/PostSplit.cpp`) → the post-split arrays
   `engine_setup_data_manager` consumes. This is either an identity (K=1)
   pass-through, or the split `camhost::plan_split_faces` plans for a wide
   camera when `warp_to_pinhole` is enabled (`warp_spherical_to_pinhole` for a
   panorama).

## The split

A wide camera is rendered as pinhole faces, one per frame of a fixed table:
five around the optical axis for a fisheye (front, +x, +y, -x, -y), the six
cube faces for a panorama. **Never more than one face per frame.** A frame is
one 90-degree view, and a view is the unit the per-image appearance models are
sized by -- bilagrid and PPISP hold one slot per post camera -- so cutting a
frame into tiles would cost a slot per tile and hand each model a piece of a
view.

Every face has the focal a 90-degree face of `ceil(sqrt(W*H/K))` pixels would
have -- the density of an uncropped split -- and is **cropped to the rays the
lens holds**: the planner rasterizes each frame's visibility (a valid
projection, by the GPU warp's own fold test, that lands inside the image),
takes the bounding box, rounds it up to 32 px and to no less than half the
frame -- a side band is at least the 45..90-degree ring, never a sliver --
and seats the face over it inside the frame. A frame holding under 0.2% of
the image's rays is dropped, the tolerance `spirula geometry --check` accepts
as not a hole.

What the crop does NOT buy is rendering time, which is why the faces of one
camera share a size by default. Masked tiles are skipped (below), so a masked
pixel costs almost nothing, while every render pass costs 1-2 ms a step --
a projection of every splat, a sort, the loss -- and the fused
projection-backward optimizer, which needs a single pass, is worth another
10%. Measured on an RTX 5070 laptop: going from 2 to 5 passes added 21% to a
step on a 200-degree capture, and from 3 to 4 added 15% on a cropped one.

### The frame behind the lens

`--warp-back-face` (off by default) admits a sixth face pointing backwards,
and then only when a quarter of that frame is visible -- which needs a lens
seen past 135 degrees. On a real fisheye what fills that direction is the lens
**folded over itself**, and the face is not free: it is another face's worth of
pixels in every pass, one more appearance slot per image (a 20% larger
bilateral grid, since bilagrid and PPISP are sized per post camera) and a
mirrored image for the optimizer to fit splats to. It is usually masked out
anyway. A panorama always takes all six.

### One face size, or one per lens

`--warp-face-fit` decides whether the faces of one camera share a size.

- **`uniform`** (default): one size for every face, the largest crop per axis,
  so a batch stays one tensor, renders in one pass, and the fused optimizer
  applies. A 180-degree or a cropped fisheye draws five full faces whose side
  faces are about half masked; the rasterizer skips those tiles.
- **`per-face`** gives each frame's crop its own face and renders **one pass
  per distinct size**, accumulating gradient across the passes. Every pass is
  weighted by its face count, so a face carries exactly the weight it would
  in one batch -- the loss, the gradient and the densification score are the
  uniform plan's, only the pixels differ. It draws 15-40% fewer pixels, which
  is the lever for a GPU that cannot hold the uniform batch, at the cost
  above. Without the fused optimizer the world-gradient buffers come back, so
  on a lens whose side bands are nearly full it can even use MORE memory.

Measured, 2000 steps on an RTX 5070 laptop, wall time with load and eval:

| capture | fit | faces | passes | time | peak VRAM |
|---|---|---|---|---|---|
| 1000x1500 fisheye, 108x162 deg | uniform | 5 x 548x548 | 1 | 27.6 s | 804 MiB |
| | per-face | 548x548, 2 x 548x320, 2 x 548x274 | 3 | 31.1 s | 692 MiB |
| 960x960 fisheye, ~200 deg | uniform | 5 x 430x430 | 1 | 32.3 s | 818 MiB |
| | per-face | 430x430, 4 x 430x352 | 2 | 35.4 s | 858 MiB |

For the record, the tiled plan this replaced -- the front cut in two and four
half-height bands, six tiles of 548x298 -- ran the first capture in 25.3 s at
736 MiB: 9% faster and 9% smaller than five full faces, paid for with a sixth
appearance slot per image and two slots on one view.

With `--split-batch` active on a step of several images the engine renders
one pass per input image anyway, and `per-face` adds its passes on top: the
first capture at two images a step runs 54.8 s / 886 MiB uniform against
57.6 s / 696 MiB per-face. A lens whose visible rays fit one face is not split
at all.

### Skipping masked tiles

Cropping a face to its lens leaves the corners of the crop masked out anyway --
a rectangle cannot follow a circle -- and the rasterizer runs over those pixels
in both directions. So the intersector leaves them out: a tile every pixel of
which the mask excludes emits no (tile, splat) pair, which shrinks the sort and
gives the raster an empty range to render, forward and backward.

This is exact because a masked pixel reaches nothing: the per-pixel terms are
gated by the mask, the fused SSIM's window statistics are conditional on it,
and the multi-scale pyramid pools over the unmasked children only. Two terms
would read a masked pixel -- alpha supervision, which is what "cut out
background" means -- and where either is on, tiles are not skipped. Nothing is
skipped for a render with no mask, for the eval split, or for the GUI's compare
view, all of which render every tile. `SS_TILE_SKIP_LOG=1` reports what a run
skips and `SS_NO_TILE_SKIP=1` renders everything, which is how the saving was
measured.

A tile is kept when an unmasked pixel is within ONE pixel of it, not only
inside it: the depth-to-normal stencil reads its neighbour, so a tile flush
against the boundary still feeds a live one. At zero margin the warped
`engine_train_parity` case moves; at one it is bit-identical, which is the
check that keeps this exact.

Measured, 600 steps on an RTX 5070 laptop, `SS_NO_TILE_SKIP=1` against the
default:

| capture | tiles skipped | raster tiles | + appearance |
|---|---|---|---|
| 960x960 fisheye, ~200 deg, 5 faces | 44% | 8.9 s -> 8.0 s | -> 7.7 s |
| 1000x1500 fisheye, 108x162 deg, 5 faces | 52% | 31.7 s -> 28.0 s (2000 steps) | |

Skipping 44% of the tiles buys 10% of the step, not 44%: projection, the sort,
the optimizer and the loss are all still paid in full, and the tiles that go
are the cheap ones -- a masked corner holds few splats.

The appearance backward takes the same pixels a second way. A masked pixel's
incoming gradient is zero, and every gradient bilagrid and PPISP produce from a
pixel -- grid, parameter and image alike -- is LINEAR in it, so those pixels are
skipped outright: `bilagrid_parity`/`ppisp_parity` dumped before the skip and
compared after are bit-identical (max_abs 0 tight, 9.5e-07 loose from atomic
order). That is 16% off the bilagrid backward here, 2.63 -> 2.20 ms a step.

It is not the 44% the mask would suggest, and the reason is worth recording:
the v1 gather runs one thread per (grid cell, luminance slice), only ~10k
threads in 160 blocks, all resident at once -- so the kernel takes as long as
its slowest thread, and the slowest thread is a cell whose pixels are all live.
Skipping frees threads that then idle. The lever there is not the mask but the
scan itself (every thread re-reads each pixel's RGB to bin it by luminance); the
per-pixel halves of the backward, which do parallelize, take the full saving.

One statistic is NOT identical, and deliberately so: the densification error
map is the one consumer that is not mask-gated, so without skipping a splat
seen only through masked pixels still earns a densify score, and with skipping
it does not. Gating that map to match costs about 3 dB PSNR here -- densifying
against the masked neighbourhood evidently helps the pixels that do count --
so the map stays as it is. Across seven 3000-step runs each the resulting
difference stayed inside the run-to-run spread (SSIM 0.917 +- 0.010 without
skipping against 0.905 +- 0.021 with, t = 1.3).

One behaviour follows from this and is worth knowing: the per-pixel
REGULARIZERS (alpha, normal, distortion) used to apply to masked-out pixels
while the supervision terms did not. They no longer do -- "ignore" now means
what the mask option says it means, every per-pixel term and its pixel count
alike -- which is also what makes an unrendered tile cost nothing. A run
without a mask is unaffected, bit for bit.


`spirula geometry --check` verifies the planner: every visible ray of each
test camera must land in a face, and the faces must not exceed the uncropped
pixel count.

That normalized-frame similarity is where `orientation_method` and
`center_method` act — and only `up` / `poses` is implemented natively;
anything else is approximated with a warning. Since training uses the dataset
frame, the choice moves `train_frame_scale` and the viewer's default camera,
not the training coordinates. The unported methods
(`pca`, `vertical`, `gsplat`, `focus`) still have a working Python reference:
[notes/pose-normalization.md](notes/pose-normalization.md).

`--scene-center` is the one option that DOES move the training coordinates:
it translates every camera and seed point so the chosen statistic sits at the
origin, in double precision, before anything is narrowed to float. That is
what a geo-referenced reconstruction needs -- a model millions of units from
its origin loses metres to single precision otherwise. The modes are
`point-median` (geometric median of the seed cloud), `camera-median`,
`camera-focus` (the point the optical axes converge on), `point-mean` and
`camera-mean`; `none` keeps the frame the files came in.

`auto`, the default, is `point-median` for a scene that lies far from its
origin for its size and `none` for every other: it centres when the camera
positions AND the seed points each have a geometric median more than
`--scene-center-threshold` (20) times their own radius -- the median distance
to that median -- from the origin. Precision is relative, so the test is
scale-free: an ECEF or UTM capture is thousands of radii out, a COLMAP or
Nerfstudio frame a few. The cameras are tested first and most datasets stop
there; the points' verdict uses at most 2^18 of them, and only a centring
scene pays for the full median (`dsparse::resolve_scene_center`). A dataset
without points is decided, and centred, on its cameras alone.

The shift, and the identity rotation and scale that go with it, are written to
`scene_transform.json` in the run folder in every common spelling (4x4
matrices, quaternions, Euler angles), so a downstream tool can put the
splats back into the dataset's frame without converting anything by hand.
When the dataset's `gauge.txt` gives a GPS origin (src/sfm/README.md), the file
also has a `georeference` block: the dataset frame is east-north-up metres
about `origin_lat` / `origin_lon` / `origin_alt`, so `world_from_train` and
that point together put a splat on the map.
The centre is taken over every frame before the train/eval split and over
the whole seed cloud. The eval split re-parses with the mode `auto` resolved
to, and `spirula mesh` takes the recorded centre from `scene_transform.json`
rather than measuring again (it reads neither the run's seed cloud nor its
outlier filter), so both land in the training frame. A run whose
`config.json` predates `--scene-center` resumes as `none`.

The same six modes are also a *view* setting, offered by all three viewers as
a "center" menu (camera position median by default) that moves the orbit
pivot and nothing else. `src/data/SceneCenter.h` is the one implementation;
the table of centres travels to a viewer on `ViewerRenderConfig::centers`,
and the training viewer's browser client fetches it from `/scene`.

## EXIF orientation

A phone held upright records a **landscape file plus a tag** that says to turn
it. Nothing in a reconstruction pipeline reads that tag by default -- COLMAP
does not, and neither did this one -- so a portrait capture arrives as a scene
lying on its side, and the images look wrong in any viewer that does read it.

Three things now deal with it, at three different points:

1. **Frames pulled out of a video** are written already turned by the
   container's display matrix (`app/FrameExtract.h`, `auto_rotate`, on by
   default; `spirula sam extract --no-autorotate` declines). ffmpeg does the
   same for the fallback path, so both decoders write the same pixels. The
   files carry no orientation metadata afterwards, so nothing downstream has
   to agree about anything.
2. **Photos copied into a dataset** with "Copy, re-encoded as JPEG" are
   re-encoded when their tag asks for a turn, with the turn baked into the
   pixels and the tag reset to 1. The rest of the EXIF block is carried over
   unchanged -- the focal-length prior and the GPS are what the reconstruction
   would otherwise lose.
3. **Photos read as they are** keep their tag, and `--exif-orientation` says
   what it is worth. It is a flag of `spirula sfm` and of `spirula train`, and
   **the two must be given the same value**: it decides what frame the model
   and the images share.

| `--exif-orientation` | the pixels | the model | reads correctly in |
|---|---|---|---|
| `none` | untouched | levelled by the image's own up | -- (the scene is on its side) |
| `orient` (default) | untouched | levelled by the tag's up | software that ignores EXIF, and software that reads it |
| `apply` | turned on load | levelled by the image's own up, which is now the tag's | software that reads EXIF |

`orient` is the default because it is the only one that leaves the pair usable
either way: the files on disk are untouched, so a reader that ignores EXIF
still sees images that match the cameras, while the scene itself stands up.
`apply` is for a pipeline whose every consumer applies the tag; a model built
with it describes the TURNED frame, so a training run over it needs `apply`
too, and a run that forgets is told so by name (the warning that the image is
its camera transposed).

**A mirrored tag (2, 4, 5, 7) is a compromise in `apply`.** Mirroring an image
cannot be undone by moving the camera -- the pose that fits mirrored pixels is
the mirror image of the real one -- so only the rotation is applied and the run
warns. `orient` needs no compromise: a mirror does not move which way is up.

**Every model sees the picture upright; every map it produces is written in
the stored frame.** SAM and the geometry networks were trained on pictures the
way up they are meant to be shown, and a photo case 3 left alone is not that
way up. So masking and `spirula geometry` turn what goes IN by the tag
(`app::load_upright`) and turn the mask, the depth and the normals back out by
its inverse (`app::inverse_turn`) -- a normal map's vectors along with its
pixels, x and y being image axes. The files beside an image are then in the
image's own frame, which is the pair `orient` and `none` need; `apply` turns
both together on load, so it needs the same pair.

**The GUI's previews are the same pictures.** "Try the mask" goes through
`gui/PreviewFrames.h`, which applies the input's `app::FrameLook` -- the turn
above, the downscale, a 360 file's unwrap into views -- and for a video
decodes through `app::extract_frames_at`, the entry point extraction itself
uses. So the frame on screen is the one the masker sees, and a click on it
names a pixel the run will read. The geometry preview reads its frames STORED,
because those come with a camera that describes the stored pixels, and turns
the warped FACE instead -- exactly as `spirula geometry` does.

One thing this does not reach: `spirula sfm merge` has no features to read the
tag from, so it reads it back off the image files (`sfm/map/Orient.h`,
`fillExifOrientations`); without `--image-dir` it falls back to the image's
own up.

## Train/eval split

`eval_mode` selects the strategy:

- `all` (default) — every image trains.
- `fraction` — linspace-spread `ceil(N * train_split_fraction)` train images.
- `interval` — index `% eval_interval == 0` is eval, rest train.
- `filename` — basename contains `train` / `eval`.

`validation_fraction` additionally holds out a linspace-spread slice, scored
like the eval split every `validation_every` steps (masked PSNR/SSIM when the
view has a mask), after colour correction and alignment like eval's `cc_`,
`al_` or `alcc_` metrics: `validation_color_correct` and `validation_align`,
unset, turn them on with an RGB bilateral grid or PPISP and with the
calibration warp. Both score a fisheye or panorama that training splits into
faces as its original image, so scores compare across split settings;
`eval_on_faces` scores the faces instead. A view's mask is the pixels whose
colour trains, region masks (`roi_mask_pixels`) included. `early_stop_patience` checks without a gain stop the run; a
gain is `early_stop_min_delta` dB of PSNR and/or `early_stop_min_delta_ssim`
of SSIM, as `early_stop_metric` combines them. `early_stop_restore_best` keeps
the best model in host memory (a file in the run folder when RAM is short) and
restores it at the end unless the final model scores at least as well.
Frames whose camera position exceeds `outlier_threshold` MADs from
the geometric median of all camera positions are rejected (default: off).

`require_image_files=false` keeps frames whose image file is missing — the
standalone viewer uses this to load camera poses from a dataset shipped
without pixels. Geometry processes only photos it can resolve. For Metashape,
it matches whole names from the project photo table or camera labels. This
prevents a partial match from applying a missing photo's calibration to a
different photo.

## Resolution

Every camera trains at its own image file's resolution. The parser probes each
file (`data/ImageProbe.h`, handed in as `DatasetParserConfig::probe_image_size`)
and takes the per-axis minimum of that and the reconstruction's stored size,
scaling `fx/fy/cx/cy` to match — so a reconstruction built at full size against
an `images_2` / `images_4` folder needs no flag, and never renders pixels the
images cannot supply. It warns once per distinct (image, camera) size pair, and
separately when the two disagree in *shape* by more than a pixel, which means
the images do not belong to the reconstruction.

`train_resolution_divisor` then divides that further (`downscale_rounding_mode`
picks floor/ceil/round per side): 2 halves each side, 0 or 1 trains at the
images' own size. This is the "train smaller to go faster" knob — the GUI's
Image resolution combo writes it — and it is relative to the images, not to the
reconstruction.

When the divisor is a whole number above 1, `cache_downscaled_images` (on by
default) keeps the shrunk colour images beside the originals, at
`<image_dir>_<d>/<same relative path>` (`data/DownscaleCache.h`), and later
loads decode those, so a run over large images stops being bound by decoding
them. The same folders serve every load at half its file's size or less:
progressive stages and `max_resolution` read the coarsest of `<image_dir>_<d>`,
`_<2d>`, `_<4d>` ... (`_2`, `_4`, `_8` ... without a whole divisor) that
still covers the load, write it on first use, and filter it the rest of the
way. Each is the previous one halved, rounded down.

- **Formats.** JPEG and PNG sources only. 8-bit grey and RGB copies are JPEG
  at quality 95 without chroma subsampling, whatever the source's format;
  16-bit images and images with alpha keep a PNG at their own bit depth,
  alpha filtered premultiplied, so a composite colour still applies when they
  load. A copy keeps the original's name, so `images_2/x.png` can hold JPEG
  data; every decoder here reads the format from the bytes. EXR and TIFF are
  not copied.
- **Pixels.** A copy holds the file's own pixels, area filtered; the EXIF turn
  and any composite apply when it loads, so all of them share one copy. The
  run that writes a copy trains on the bytes it wrote, so cold and warm runs
  agree. Against cache off, a JPEG copy differs by its compression error,
  40-43 dB PSNR on photographs.
- **Reuse.** A file already there is used when its size is the original's
  divided by the factor under any rounding mode and it ends like a whole file;
  otherwise a finer copy or the original loads, and that file is never
  overwritten. An edited original keeps its old copy until the folder is
  deleted, which is always safe.
- **Discovery.** Each folder Spirula writes gets a `.spirula-downscaled`
  file. SfM and the app's image scans skip marked `<name>_<digits>` folders;
  one without the marker, such as a dataset's own `images_2/`, stays an
  ordinary folder.
- **Disk.** Writing stops with a warning once it would leave the volume with
  under 4 GiB free; loads then decode the originals.

Sidecar masks and training mask settings have no effect on the cached colour.
Masks, depths and normals are not affected: they load at their own size
whatever the divisor. On 60 MP JPEGs at divisor 8, 500 steps took 49 s
uncached, 10 s on the run that writes the cache, 5 s after. A cap or a
fractional divisor that leaves the camera above half its file's size per side
has no copy, and each load decodes the full file and filters it down.

A copy costs a full decode and an encode once, and then saves most of the
decode. One thread on a Ryzen 7 7800X3D, decoding from memory, Mip-NeRF 360
garden (17.4 MP JPEGs at 0.64 bytes a pixel) and a 1920 x 1920 video
extraction at 0.20 bytes a pixel:

| Load | garden | 1920 x 1920 |
|---|---:|---:|
| Original, full decode | 140 ms, 11.1 MB | 24 ms, 0.75 MB |
| `_2` copy: encode, then decode | 116 ms, then 38 ms, 2.4 MB | 22 ms, then 6.9 ms, 0.52 MB |
| `_4` copy: decode | 8.9 ms, 0.77 MB | |

A caller with no image decoders leaves `probe_image_size` null and gets the
reconstruction's resolution unchanged; the WebAssembly viewer does exactly that.

## 360 cameras (GoPro MAX and MAX 2 `.360`)

The ten views of a frame share one file stem under `cam0/` .. `cam9/`, so
`--rig cam0,cam1,...,cam9` (Spirula Studio: the input's rig row, on by
default for a `.360`) reconstructs them as one pose per frame. Spirula Studio
also hands the reconstruction the rotation it cut each view at, as the start
of a refinement in which the five views of one lens keep its centre --
`src/sfm/README.md` "Rigs". Without that (a bare `--rig`) the inter-view poses
are calibrated from the capture instead.

`src/app/Pano360.h` is the one implementation: it recognises the packing,
plans the views, and resamples them. Both decode paths go through it -- ffmpeg
is asked only to decode and to cut the strips out, never to warp, because its
own `v360=eac` insets every face by 2 px, which puts a 4 px step across the
seam between the two tracks.

### The frame layout

A `.360` is an MP4 with **two HEVC video tracks** (streams 0 and 5 on a MAX,
0 and 4 on a MAX 2 or a MAX TimeWarp, 0 and 1 once GoPro's app has remuxed it --
enumerate them, do not hardcode).
Together they are a YouTube-style **EAC 3x2 cubemap**: the first track is the
top row (LEFT, FRONT, RIGHT), the second the bottom (DOWN rot270, BACK rot90,
UP rot270). Faces are square and as tall as a track. Each track carries three
of them plus **two overlap strips**, inserted at the centre lines of its
two side faces, which is where the two lenses meet:

| mode | track | face | strips | canvas |
|---|---|---|---|---|
| 5.6K (MAX, MAX 2) | 4096x1344 | 1344 | 2 x 32 | 4032x2688 |
| 3K (MAX)          | 2272x736  | 736  | 2 x 32 | 2208x1472 |
| 8K (MAX 2, 10-bit) | 5952x1920 | 1920 | 2 x 96 | 5760x3840 |
| 8K (MAX 2, 8-bit)  | 5888x1920 | 1920 | 2 x 64 | 5760x3840 |

So `face = H` and `strip = (W - 3H)/2`, and the canvas is the frame with each
strip cut at its middle -- which is exactly where each lens's copy of the seam
ends, so a bilinear tap either side of the cut stays on its own lens.
Within a face the mapping is equi-angular: `u_cube = tan(pi/4 * u_face)`.

These numbers were measured on the sample captures, not taken from a
specification: the hard content cuts sit at x=688 and x=3408 in a 5.6K frame,
and a scan of the seam energy between the two tracks minimises at
face=1344/strip=32 (1.24 against 1.50 for the constants in ffmpeg's
unmerged `gopromax_opencl` patch, which are wrong). The canvas the filter
graph builds is bit-identical to the one the in-process path assembles.

### A MAX 2 that repeats one lens

Some MAX 2 files hold only one lens's picture. The cube map is the usual one,
but the second lens's half of it -- the outer half of each side face, the back
face, and the halves of the down and up faces beside it -- repeats the first
lens's picture turned 180 degrees about the vertical. Nothing in the file says
so: `PRJT` is "EACO" and `PMOD` the same either way (`[48, 2016, 2016, 48]` at
5952, `[32, 1984, 1984, 32]` at 5888), and so is the frame size. By firmware,
on the files met so far:

| firmware | tracks | lenses |
|---|---|---|
| H24.02.01.09.71 | 5952x1920 | both |
| H24.02.01.14.00 | 4096x1344 | both |
| H24.02.01.22.00 | 5888x1920 | both |
| H24.02.01.12.70 | 5952x1920 | one, repeated |
| H24.02.01.22.72 | 5952x1920 | one, repeated |

Measured on `Clip 2.360` (12.70) and the 22.72 sample:

- In the first track, each outer half face is the opposite inner half face
  again, 3936 px over -- two faces and a strip, which is 180 degrees of
  azimuth on the cube. SIFT finds 500-1400 matches between those halves, and
  10-38 (all at the seam strips) on the two-lens files.
- In the second track, the two halves of the down face are each other turned
  180 degrees about the nadir (a similarity fit: 178.9 degrees, fixed point
  (1014, 981)), and likewise the up face about the zenith (-179.4 degrees,
  (4959, 973)).
- The back face is the front face, turned as the cube map stores the back:
  1282 matches, a pure quarter-turn of pixel coordinates to 2.6 px.

Read as two lenses, such a file's back views are a second copy of the front
ones posed facing the other way. A run that did so registered all its images
at 0.62 px, but only by placing the back lens 4.8 units from the front one,
behind the scene it copied. Its front views were sound: the front face as a
pinhole of 1088 px on 2176 holds 0.57 px in its outer band over 67k
observations, so the first track's middle 1920 px are a 90-degree face.

Until this was understood, these files were read as a "panorama pair", a
whole equirectangular panorama in each track. That put one lens's 184 degrees
across 360 -- the numbers that seemed to place it (1008 = 960 + 48, 2016 =
1920 + 96) are the cube map's own half faces and strips. The panorama-pair
layout stays, for a file that is one: `--360-layout pair`, or the
"(panorama pair)" entries of "Unwrap into". Auto never picks it -- the frames
settle which lenses carry a picture, not the packing.

The frames decide (`app/Pano360Probe.h`), for every file that says it is a
.360 by its tags or its name: three early frames of the first track, at 0.5,
1.5 and 3 s and half size, are read two ways (`pano360_evidence`):

- **Seam echo.** In a two-lens cube map, the half strip after each cut is the
  other lens's copy of the half strip before it, so the gradients there
  correlate across one strip's shift: 0.64-0.91 on the 8K files, 0.00-0.03 on
  the repeated ones. A 5.6K cube map's 32 px strip is no such copy: 0.00-0.22.
- **Lens repeat.** The second lens's outer half faces against the first
  lens's half faces 180 degrees round, as 16 px block means with each block
  row's mean taken out (sky over ground matches between any two halves):
  0.52-0.81 on the repeated files, 0.21 or below on every two-lens one, echo
  or not.

An echo means two lenses; otherwise a repeat of 0.4 or more means one, and
the back lens starts switched off. Anything else -- a 5.6K file, or a start
too dark or plain to show either -- keeps both. The CLI decodes in process
where it can and with ffmpeg otherwise; the GUI's source probe decodes in
process only while the preview may use the device, and asks an undecided file
again once it may.

The lenses are switched as a dual fisheye's are: "Front lens" and "Back lens"
beside the source preview's view buttons (`PrepInput::active_lens`), or
`--360-lenses auto|both|front|back`. The front lens is the one the first
track's middle face looks through. A lens switched off drops its five views,
the others keeping their folders (`cam5`..`cam9` are the back lens's whichever
is on), and a panorama goes black over its half -- which is masked: the fixed
areas cut it, shown as "Lens off" in their "Fisheye border" column, a border
computed from the sphere rather than fitted (`app/SphereLenses.h`,
`equirect_lens_region`), and `sam extract` writes the same masks itself
beside the frames. A dual fisheye stitched to a panorama would cut its lens
the same way. The source preview's first view is what the run will write, so
a misread shows there before anything is extracted. On the 6 s `Clip 2.360`
panorama run: 12 frames, each masked to its front half, 12 of 12 registered
at 1.07 px.

### What it is unwrapped into

`--360 faces` (the default) cuts **ten perspective views, five per lens**;
`--360 equirect` makes one 2:1 panorama; the GUI offers the same two under
"Unwrap into", each with the layout to read the tracks as -- one row per 360
video when there are several, each after the first starting as "same as
above". (A panorama pair gets **six** views; a file read with one lens, that
lens's five, or a panorama whose other half is black and masked.) Faces are
the default because a MAX file is **not stitched**:
the two lenses meet at azimuth +-90 degrees -- the centre line of the side
faces -- with real parallax across that seam, and no single camera model
describes both sides of it.

So the split is per LENS, not per cube. Each lens owns the hemisphere in front
of it, and that hemisphere is cut the way a cube cuts it: the face on the lens
axis, plus the near half of each of its four side faces. Every view then reads
one lens alone and is a true pinhole camera whose pose is that lens's.

| view | size | field of view |
|---|---|---|
| on the lens axis | `S` x `S` | 90 x 90 degrees |
| above / below it | `1.08 S` x `0.41 S` | 97 x 45 |
| left / right | `0.41 S` x `1.08 S` | 45 x 97 |

Three details are load-bearing:

- The side views are **tilted 67.5 degrees** off the lens axis, so their inner
  edge meets the axial face's edge and their outer edge lands on the seam.
- They are **wider than 90 degrees** along the seam. A view tilted off the axis
  narrows in azimuth as it approaches the seam, so at 90 it would leave a wedge
  uncovered between neighbours; `atan(1 / cos 22.5deg)` = 47.3 degrees of
  half-angle circumscribes the half face exactly. Widening that axis is free --
  it runs parallel to the seam.
- Each view keeps the sphere's own up, which is why four of them are portrait:
  all ten then agree on which way gravity is, and a learned detector never sees
  the same wall rotated 90 degrees.

Measured over a 8-million-direction sweep: no view sees both lenses, and
0.100% of the sphere is in no view -- a 0.03-degree hairline at the seam, which
is the rounding margin that keeps a bilinear tap off the other lens. Views
overlap on 5.9% of the sphere.

All ten share one focal length in pixels (`S/2`), so a single `--focal` covers
them; `--camera-mode single` then leaves three cameras, one per image shape.
The pixel budget is 12.6 MP a frame at the default `S`, against 13.6 MP for the
six-face cube this replaced.

`--360-size` sets `S` (the GUI has it under Advanced); the default is 1.125x
the source face, 1504 px at 5.6K. Holding the density at the *centre* of a
rectilinear face would take 4/pi = 1.27x, and the extra goes to the corners.

Ten views per frame multiply the image count, and the views of one frame share
no features: they are held together by pairs across TIME, so pairing must stay
content-based (`--pairs prefilter`, or COLMAP's vocabulary tree) rather than
sequential, which would give ten disconnected chains. The rig ties them
together directly -- `docs/notes/sfm-rig-constraints.md`.

Equirectangular remains available and is one image per frame, but it puts both
lenses into one spherical camera, seam and all, and reconstruction downsamples
it to `--max-image-size` (1600 px for the learned front ends at `--quality
high`) -- about 4.4 px per degree, against 16.7 for a 1504 px face.

### Are the views pinhole?

Yes. Every view is resampled from a projection the camera computed, so it is
an ideal rectilinear camera, and reconstruction agrees. With the focal left
free and OpenCV's distortion terms on top, 45 frames of each layout:

| capture | pinhole | OpenCV k1, k2 | OpenCV |
|---|---|---|---|
| MAX 5.6K cube map, 440 views | 100%, 0.69 px | 0.005, -0.001 | 100%, 0.67 px |
| MAX 2 8K cube map, 390 views | 80%, 0.50 px | 0.0002-0.008, below 0.004 | 80%, 0.50 px |

(The 80% is the view of the car bonnet the camera rode on.) The MAX 2's three
view shapes all settle within 0.3% of the planned focal. On a MAX the half
views come out 3% shorter along the axis that points away from the lens --
fy 728 against 752 for the views above and below, fx 729 for those beside --
the lens's own calibration near its rim, which the per-shape cameras of
`--camera-mode single` absorb without a distortion model.

### What it cannot do for you

- **Orientation.** A `.360` records nothing about how the camera was mounted,
  so an inverted mount comes out upside down until `--360-orient 0,0,180` says
  otherwise. That knob is deliberately CLI-only: the `gpmd` stream carries
  GRAV, CORI, IORI and GPS5, so levelling belongs to a reader of those rather
  than to three sliders nobody can visualise. `src/sfm/core/Telemetry.h` reads
  them and `viewer/telemetry.html` plots them, but nothing consumes them yet;
  `docs/notes/imu-gps-for-sfm.md` is the plan for what will.
- **The operator.** Whoever is holding it is in the downward and rearward views
  of every frame of most captures, and wants masking out.

### A dual fisheye, stitched by its own calibration

A dual-fisheye file whose maker calibrated its lenses -- an Insta360 `.insv`
(X4, X5, X4 Air, Antigravity A1) or its `.lrv`/`.prx` proxy, a DJI `.OSV`
(Osmo 360, Osmo 360 II, Avata 360) or `.LRF`, an Xtra 360 `.XTV`/`.XRF`, a
QooCam 3 Ultra `.mp4`, a folder of Insta360 `.insp` photos -- can be
unwrapped the same two ways: "Stitch into" in Spirula Studio (one row per such
input, "Fisheye lenses, as recorded" by default), `--360 faces|equirect` on
the command line for a video (`off`, the lenses as recorded, unless asked).

An `.insp` folder is stitched as it is imported, each photo through the
calibration of the first photo of its size (each carries its own trailer),
into a JPEG per view under the photo's name; its EXIF goes along, its focal
dropped. A redo of the frames clears what the last cut or stitch wrote, since
no photo of such a folder is ever moved there. A GoPro `.360` needs none of this: it is already a
cube map, and its GPMF `LENS` is a serial, not a calibration.

`app/Pano360.h` treats it as one more packing (`Fisheye`): the canvas is the
two tracks side by side, or the one track of a proxy or a QooCam as it is,
and a direction reads the lens whose axis it is nearer, through that lens's
own model (`sfm/core/LensModel.h`, the same one the reconstruction refits).
Within 2 degrees of the seam it reads both and blends. The stitch is at
infinity: DJI states no baseline (its ladder's rung at infinity is the one
read), and an Insta360's 32 mm between lenses doubles anything near the seam:
1.8 degrees apart at a metre, 0.7 at the ceiling of a room. Faces are cut per lens as above, each
lens's five fed by it alone.

Which way is up is the first lens's picture's up, which every handheld here
records upright. The two drones fly with their lenses vertical, so their
calibration readers say up is the sky lens's axis: the A1's second track, the
Avata 360's master lens. Anything else mounted sideways takes
`--360-orient`.

The lens switches work as on a `.360`: a lens off leaves its half of a
panorama black and masked as a fixed area, and its faces out. The manifest
marks a stitched capture `lens: false`, so its file's lens calibration is not
applied to the views.

A QooCam keeps its calibration in the `kvar` box's `LENS` string: per lens a
digit, then 133 bytes in hex -- `KaNDaOC@mERa`, `ff 31 33`, the lens index,
the u32 frame all lenses share side by side (13888 x 6944, each 6944 square),
then floats f, cx, cy, theta k1..k4, 16 zero bytes, a rotation and a
translation. The rotation is camera from world: read so, cables and a building
edge meet across the seam to a pixel on three clips (firmware 1.0.0 and
1.0.1); transposed, they slip 1.3 degrees. The translation's unit is not
stated, so it is left out.

Checked on one frame of every camera above, and end to end on 6 s of the X4
with its second lens off: 12/12 frames masked and registered at 1.00 px. Twenty
X5 `.insp` photos: as panoramas 20/20 at 1.06 px; as the first lens's five
views, 100/100 at 0.44 px.

When a camera splits front and back lenses across two single-track files in the
same directory (such as Insta360 X3 5.7K `VID_*_00_*.insv` and
`VID_*_10_*.insv`), `guess_source_rigs` pairs matching lens slots onto one shared
`dual-fisheye` rig (`rig_dual_fisheye`), and the streaming extractor carries the
leader video's selected source frame indices across to the companion video
(`Synchronize lenses` on) so sharpness windows, adaptive FPS, and camera tracking
yield matching filenames for `dual-fisheye` rig pairing. Single-file two-track
`.insv` captures handle both lenses inside one rig automatically and can either
unwrap to `Cubemap` (`Stitch`) or reconstruct directly as raw dual-fisheye images
(which is the required mode when working with two separate `.insv` files).

## Training after dataset creation

On the GUI's New Dataset screen, enable **Start training after dataset creation**
to begin training when all dataset steps finish successfully. Choose a built-in
or saved training preset and optionally override the step count, maximum splats,
SH degree and floater suppression. Empty numeric fields and **Floater suppression
per preset** inherit the preset's values. These controls are also available
for batch training and partition queueing.

The training settings are captured when dataset creation starts. Failed or
cancelled dataset jobs do not start training. Training uses the resulting image
and mask folders and writes runs under the dataset's `outputs/` folder.

## Dataset finish command

In New Dataset, open **Advanced → Additional Options** and enter a
**Command to run at the end**. The app remembers it for individual dataset jobs.
Click **Test** to run it with a sample message and see the result in the log.
From the CLI, pass `--finish-command` to `spirula sfm auto`:

```sh
spirula sfm auto photos/ -o dataset/ --finish-command \
  "curl --fail https://example.invalid/webhook --json '{\"content\":\"{message}\"}'"
```

The command runs on success or failure. Cancelling skips it. `{message}` is
replaced with a one-line result and stays within a single argument, including
inside a webhook's JSON payload. The program runs directly without a shell.
The CLI waits for the command and returns the reconstruction's exit status.

## Frames out of a video

One frame every `skip` source frames, the sharpest of a window of `keep`
around each (`app/FrameExtract.h`). Both decoders use the same selection
windows and source-frame naming; CPU and GPU sharpness scores can choose
different near ties.

**Each video says how its own frames are chosen**, by a rate (optionally adapted
to its motion) or by SLAM. In the GUI that is the **Frames to keep** table under
Settings, a row per video:

| column | |
|---|---|
| Choose by | Frame rate, or SLAM ("Tracking the camera" below) |
| FPS | frames per second of video; 0 keeps every frame |
| Adapt to motion | Off, On its own, or a group: the videos of one group share their frames ("Adaptive spacing" below) |
| SLAM overlap | the view each kept frame shares with the next, as 0.8 or 80 |

A row below the first may follow the one above, shown as `^`, so the first row is
the dataset-wide setting and a dozen clips off one camera stay one decision. It
is also what a preset carries and what every item of a batch starts from. Each
column follows the last row above that *uses* it: a rate typed into a row that
is on SLAM now reaches nobody. "Same for all videos" clears every row back to
`^`. The videos of a synchronized rig have to agree on all of it, which the
rig's own warning offers to do.

`video_sampling()` (`app/gui/DatasetPrep.h`) is the one answer to what a row
comes to; the first video's values are `PrepJob`'s, the others' are on
`PrepInput`.

On the command line, options before the first `--for` are for every video and
those after a `--for` for the videos it names:

```sh
spirula sam extract walk.mp4 pan.mp4 drone.mp4 -o data/images \
    --fps 2 --adaptive --for drone.mp4 --slam --for pan.mp4 --fps 1
spirula sfm auto --manifest data/manifest.yaml -o data
```

`walk` and `pan` share one adaptive budget at 2 and 1 fps and `drone` is followed
by SLAM. Each video's frames go to `data/images/<video>/`, its track to
`data/tracks/<video>.track`, and `data/manifest.yaml` states the tracks, the
files that carry sensors and the rigs of `--sync` videos for the reconstruction;
a manifest already there keeps everything else it says. `--for`
takes several names, and `*` and `?`. In one, `--fps`, `--skip` or `--adaptive`
takes its videos off a `--slam` given for all. A ROS bag is extracted in a run
of its own.

On a multi-video rerun, successful extraction replaces the numbered frame
images for each video in its output folder and any `camN` subfolders.

A workspace records what its frames were extracted with
(`.spirula-dataset.json`, docs/notes/dataset-rerun.md). A re-run whose answer
differs -- a different rate, a different unwrap, another clip in the list --
asks before it goes back to the video, and drops the features and matches that
describe the old frames.

### Decoder selection

`spirula sam extract --decoder auto` and the GUI's normal extraction try the
built-in decoder first. A video queue alone does not establish support: the
codec profile, chroma subsampling, bit depth and dimensions must also fit the
device. If the native decoder cannot open the input or initialize its first
decode session, Auto logs that reason and uses external FFmpeg software
decoding for that input. Other inputs can still use native decoding.

`--decoder builtin` remains strict. `--decoder ffmpeg`, or the GUI's
"Force external decode" setting, explicitly uses software decoding
(`-hwaccel none`), not another attempt at the unsupported hardware profile.
FFmpeg must be installed or selected in the tool locations. Cancellation,
invalid options and decoding errors after startup are not retried as successful
extractions; output already produced is not silently replayed.

For example, HEVC Main10 10-bit 4:2:0 support does not imply HEVC RExt 10-bit
4:2:2 support. LOG is a separate colour encoding, not a decoder capability.
A missing MP4 `moov` index is a damaged or unfinished container, not a profile
limitation; switching decoders cannot reconstruct that missing index.

### A clip of a video

Only part of a video can be used: drag the handles under the dataset screen's
preview, or `spirula sam extract --start 1:30 --end 2:45`. Shared extraction
keeps the **source** frame index as the filename with either decoder, including
the GUI's software fallback. Builds without `SS_BUILD_SAM` retain the legacy
candidate-file route, whose clipped stems instead use a recorded `time_offset`.
Stored capture timing remains authoritative when frames are reused. Missing
video provenance requires explicitly rebuilding the frames; Keep cannot
silently reinterpret their names. Confirm **Redo them** or choose **Frames again**
on the dataset screen to authorize replacement. Batch rows cannot give that
consent: they fail without changing the existing frames or dataset record, so
rebuild interactively first or choose a fresh output folder for the batch.
Changing the clip also re-extracts.
See docs/notes/source-preview.md and docs/notes/dataset-rerun.md.

### The exposure each frame records

Several cameras log their exposure per frame beside their IMU
(`sfm/core/Telemetry.h`): a GoPro's `SHUT` and `ISOE`, the Insta360 trailer's
shutter record, a DJI Avata 360's ISO and shutter, a QooCam's `EXP`, the
`.SRT` a DJI drone writes beside its video, and the per-frame logs of the
Android apps VideoIMUCapture and AI Capture
(`docs/notes/imu-gps-for-sfm.md` section 2.8). Shared extraction writes the one
nearest each frame into that frame's JPEG as EXIF `ExposureTime` /
`FNumber` / `ISOSpeedRatings`, timed `index / fps` exactly as SfM times
the frame, so the `hdr` preset's `--ppisp-exposure-from-exif` seeds PPISP from
video as it does from photos. Nothing else goes into the block: no focal, no
orientation, no GPS (SfM reads a video's GPS from the video or its `.SRT`). It needs
the telemetry reader and shared extraction, so a build without `SS_BUILD_SFM`
or `SS_BUILD_SAM` writes none, and a PNG frame carries none.

Only a DJI drone's `.SRT` and AI Capture log an aperture, and only some videos log an ISO,
so the trainer compares images across sources only when each records shutter,
aperture **and** ISO.
An image missing any is compared only with its own folder's images that record
the same factors, and each such group starts at its own mean. A night video
locked at 1/500 s with an unlogged auto ISO is as bright as photos taken at
1/50 s; compared on shutter alone, the photos would count as over three
stops brighter.

A 360 photograph -- an Insta360 `.insp`, cut into one JPEG per lens -- keeps
its own EXIF through the cut: exposure and GPS as written, the focal cleared
because it describes the whole frame, not one lens.

The input preview's Sensors tab plots what a video logged or a folder's EXIF
records, in stops about its mean, before anything is extracted
(`docs/notes/source-preview.md`); so does `viewer/telemetry.html`.

### Colour LUTs

Log footage is flat; a video row can name a 3D LUT that is baked into its
frames as they are extracted, so SfM, masking, depth and the trained model all
see the maker's intended Rec.709 colours. The GUI shows the column only under
Advanced (the row says which LUT is in effect either way); `spirula sam
extract --lut <file.cube | name | auto>` is the same thing on the command line.

- **Automatic** is the row's default. A camera original whose own metadata
  says it was shot in a log profile Spirula knows gets that maker's LUT --
  DJI D-Log and D-Log M (Osmo 360, Osmo Action 5 Pro, Avata 360), GoPro
  GP-Log on a MAX 2, Sony S-Log3/S-Gamut3.Cine, Panasonic V-Log
  (`sfm::video_log_profile`, in builds with the built-in SfM). The colour tags are never evidence: log clips
  are tagged BT.709 or BT.2020 like any other. Otherwise a row takes the
  choice made on a row above it, as the rate column does; a detected LUT
  stays with its own file.
- **The built-in LUTs** are formulas: each maker's published log curve and
  gamut, then a look fitted to what the maker's own LUT does to natural
  photographs -- 0.1 to 1.6 of an 8-bit level off it on average there -- or,
  for GoPro, GoPro's own exact formulas (docs/notes/log-luts.md). Nothing of
  a maker's LUT ships, and nothing is downloaded at run time.
- **A .cube file** is read as is; one with a 1D shaper in front is refused.

The built-in decoder maps the LUT in the YCbCr-to-RGB shader before 8-bit
rounding. Shared FFmpeg extraction requests RGB48 when a LUT is selected,
scores ungraded 16-bit samples, and maps the chosen frames before quantizing
them to RGB8. Rejected-frame previews and saved rejected frames receive the
same LUT exactly once. Without a LUT it retains the RGB24 path. Higher
precision can move sharpness ties, but the LUT does not grade the scoring
input. The current and best RGB48 buffers cost about 380 MiB per 8K track,
plus about 95 MiB for selected RGB8 output, independent of window length.

The legacy GUI route in builds without `SS_BUILD_SAM` uses FFmpeg's `lut3d`.
The LUT is part of the extraction signature, so changing it re-extracts.
Apple Log and Samsung Log require a supplied `.cube`; neither has a built-in
LUT. Insta360 X6 I-Log can use `insta360-ilog`, selected explicitly rather
than inferred from BT.709/BT.2020 tags. See docs/notes/log-luts.md.

### Tracking the camera

`--slam` (the GUI: "SLAM" in the Frames to keep table) goes further than spacing by
motion: it follows the camera through the whole video first and keeps frames
by **overlap**, one number between 0 and 1 (`--slam-overlap`, 0.8): the share
of its view each kept frame has in common with the next. A frame is kept once
the camera has moved `1 - overlap` of the distance to what is near it, or --
for a lens that does not see the whole sphere -- turned that share of its
field of view away from its subject; circling something counts by the way
round alone. A short path past something far is cut finer, to about sixty
frames at 0.8, so a brief drone pass is not left with a handful. Of the
frames that would serve, the one the picture moved least in is kept. No
rate is read; standing still keeps nothing, and a stretch that could not be
followed falls back to two frames a second.

The pass costs about four times the motion pass and leaves a camera track
beside the frames (`tracks/<folder>.track`, `--track-file`), which the
reconstruction starts from: `src/sfm/README.md`, "Camera tracks", and
`docs/notes/slam-pass.md` for how it works and what it measured. A file's own
lens calibration and IMU are used where it carries them (Insta360 `.insv`
and its `.lrv`/`.prx` proxies, DJI `.OSV` and Xtra `.XTV` and their `.LRF`/`.XRF`
proxies, GoPro `.360`, which is followed as
the sphere it packs); any other video is tracked through a lens the pass works
out for itself and corrects as it goes -- focal, radial terms and centre.
A focal given by hand is where that starts (`--slam-focal <px>`, with
`--slam-fisheye`; in the GUI the input's lens model and the focal of its
first row under Advanced > Mapping > "Starting intrinsics"), and
is held as given with `--slam-lens-exact` (the GUI's "Exact" beside it),
which the reconstruction then holds too. A fisheye said without a focal
(`--slam-fisheye` alone, or a fisheye lens model in the GUI) has the pass
search fisheyes only. That table's Factory switch, on a row whose file
states a calibration, sets the file's calibration aside for the track and
the reconstruction both. The frames are extracted again when the lens
model, the focal or that switch changes, since the track goes with them;
"Extract frames again" beside "Reconstruct again" forces it. Areas drawn as never scene (the
fixed areas of an input, `--slam-mask` with shapes as `sam mask --shape`
spells them or a saved `.svg`) are not followed either, nor the camera body
a DJI `.OSV` or Xtra `.XTV` outlines. Such a video is followed across a
pan or a blurred second where its map can be found again or measured
against; where it cannot -- a wall that fills the frame, a pillar walked
into -- the track breaks there into **chunks**, each sound by itself, and
the frames between are spaced two a second. Where the accelerometer gives
no scale, the file's GPS may (`docs/notes/slam-pass.md`, "Which cameras").
A track with no scale in metres, a phone's, still starts the reconstruction
from its poses where the matches agree with them, where one chunk holds half
of the video or more. The pass is drawn as it runs, in
the "Camera track" view, under either decoder.

### Adaptive spacing

`--adaptive` (the GUI: "Adapt to motion") spaces the kept frames
by how much the **view** changed instead of by how much time passed. The rate
asked for becomes the average; the realized rate stays within `--adaptive-range`
(the GUI: "Motion spread") either side of it, and the frame count comes out the
same.

`app/FrameMotion.h` measures it. A grid of about 500 points is tracked between
small grey frames by pyramidal Lucas-Kanade, one global model is fitted to the
flow by RANSAC, and two numbers come out:

- **coverage** -- the share of the frame's content that left it, as the area of
  the frame carried over by the fitted model and cut back to the frame. Pan and
  zoom cost; roll costs only its corners, which is right, because a rolled
  frame still sees what it saw.
- **parallax** -- the flow the global model could not explain, as the 75th
  percentile of the residual. This is what a translation past something close
  produces and what a translation towards something far does not.

`cost = coverage + 2 * parallax`. The weight is the only hand-set number: a
tenth of the frame of unexplained disparity is a harder match than a tenth of
the frame of pan, and carries the triangulation the pan does not.

That per-step number is what the Motion view draws, but it is **not** what the
plan adds up. Coverage summed over a gap counts a wobble every time it passes:
a wrist that turns the frame a degree left and a degree back has moved nothing
and scores twice. So each step also carries the affine it fitted, in
unit-square frame coordinates (`MotionStep`), and the plan **composes** them
from the last kept frame to the candidate and takes the coverage of the
result -- the wobble composes back to the identity and costs nothing. Parallax
is a residual and composes through nothing, so it is still summed. Measured
over one-second gaps on two handheld DJI clips, composing drops the typical
window to 0.65-0.70 of its summed coverage and the shakiest tenth to 0.0-0.4:
that tenth used to buy frames and now does not. A sphere's steps compose to the
identity by construction (nothing leaves a sphere), so its plan is unchanged,
bit for bit.

The global model depends on what the frames are pictures of:

| capture | model | coverage |
|---|---|---|
| ordinary video | 2D affine, in the image | the frame carried over |
| `.360` | a rotation of the SPHERE, through the packing's own mapping | 0 |
| dual fisheye (`.insv`, `.osv`, `.xtv`) | a rotation of the sphere, equidistant lens | 0 |

A camera that sees every direction keeps every direction when it turns, so a
360 capture spinning on the spot scores nothing and is given frames at the
slowest rate the bounds allow. That is the whole point of fitting the rotation
in 3D rather than fitting a homography per track: on a sphere, turning is free
and only moving is not.

That also means a sphere's cost and a flat capture's are **not the same
number**. A sphere's is a residual and nothing else; a flat one's is 70%
coverage on a handheld walk, because every wobble of the wrist turns the frame
over. Measured across five clips of one walk, a `.osv` scored 0.07-0.17 per
second against 0.70-0.83 for the DJI flat clips beside it -- so pooled into one
budget the flat clips took 2.4x the rate asked for and the 360s were left at
0.28x, far enough apart to stop matching. A budget is therefore shared only
among the inputs one model measured against one angle (`same_scale`), and the
budgets themselves split by the frames the fixed schedule would have given
each. The same five clips then land between 0.66x and 1.48x.

The price is that a flat clip shot from a bench can no longer hand its frames
to a 360 that is walking. Nothing makes those two numbers comparable: turning
is free on a sphere and is most of the cost on a flat frame, so there is no
scale factor between them to find.

Within one scale, the videos of a **group** are measured together and spaced
against one view-change-per-frame, so of two clips at 2 fps the one that walks
briskly gets the denser frames and the one shot from a bench fewer. Their rates
need not agree. The budget is the frames all of them asked for, and a rate is a
video's weight in it: for the same motion, 4 fps keeps twice the frames of 2 fps
(`MotionPlanInput::rate`). Each still keeps its own bounds. A group is a letter
in the GUI, like a rig's, and `--adaptive-group` on the command line; a dataset
from when typing a rate made the group reads as those groups
(`group_motion_by_rate`).

What does NOT change the cost is the source resolution. Every source is reduced
to the same grey frame before anything is tracked (`motion_frame_size`), which
holds to 2% end to end: one fisheye clip at 3840 and 1920 px scored 0.0904 and
0.0909 per second, one flat clip at 2688, 1344 and 672 px scored 0.720, 0.707
and 0.716.

Two details that were measured rather than chosen:

- A sphere frame is analyzed at **four times the pixels** of a flat one. It
  spans three times the angle, and at flat resolution the tracking floor is
  itself a degree wide and drowns the parallax.
- The step is found by **bisection** on the wanted count, not as
  `total / count`. A burst of motion swallows several steps' budget within one
  sample and can spend only one frame of it, which left plans a third short.

It costs one extra decode pass over the first track of each video: measured at
+21% on a dual-fisheye `.osv` (whose main pass already decodes two tracks) and
up to +100% on a 1080p clip, with the tracking itself overlapped with the
decode. Nothing is buffered: a video's worth of pictures does not fit, and a
plan cannot be made until the whole cost curve is known.

The GUI and `spirula sam extract` use the same streaming decoder path when
`SS_BUILD_SAM` is enabled, including builds without `SS_ENABLE_PATENTED`,
unsupported native profiles and forced FFmpeg. FFmpeg sends pictures over a
pipe, one process per track, into `app/FrameDecode.h`: synchronized lenses,
pooled motion budgets, 360 views, masking and source frame indices remain
available. No candidate JPEG directory or per-track remux is needed.
Its software motion pass reads each frame's Y plane and uses the same
thumbnail reduction as the native path.

Only the frames a sharpness window covers cross the pipe: FFmpeg's `select`
filter drops the rest before the colour conversion. A fixed rate is arithmetic
on the frame number. An adaptive plan is a list of windows, too long for a
command line, so it goes in a filter script file in the temporary folder
(`-/filter:v`, or `-filter_script:v` before FFmpeg 7.0), removed when the
decode ends. An FFmpeg that fails before its first picture is started again
without the script and every frame is read, which the log says: the frames
kept are the same either way.

Only GUI builds without `SS_BUILD_SAM` retain disk candidates at
`fps x max(window, range)` (`gui/FrameSelect.h`). That route plans one input
at a time and records its resampled frame rate and clip offset. Retained
legacy captures keep that timing; a full-rate legacy clip with a nonzero
offset still has clip-relative, not absolute source, frame names.

The pass reports as it goes, in two places. It enters the Frames step itself --
nothing else has, since a whole rate group is measured before any of it is
written, and the panel draws no bar at all for a step that is not running -- and
moves a bar across the group's total length, naming the video it is on. A
13-minute 1080p clip scans at about 165 frames a second, so without the bar the
screen sat unchanged for over two minutes with the GPU pinned, which reads as a
hang.

The **Motion** view beside the run's other previews is the rest of it: one row
per input, in the order they were given, each drawing the view change along that
capture as it is measured and, under it, the rate the plan settled on. Every row
is on ONE scale, because a clip that moves twice as much as its neighbour is
exactly why it took the frames off it. A folder of photographs is a row that
says it has no motion rather than a gap in the list.

### Leaving out blurry frames

Choosing the sharpest frame of a window never leaves a frame out, so through a
shaky stretch the least bad frames still reach the dataset. `--blur-reject <px>`
(the GUI: "Skip blurry frames") rules on each chosen frame afterwards, and
`--similar <n>` leaves out one that is nearly the last frame kept. Both are off
unless asked for, and read nothing but pixels: no shutter time, gyroscope or
EXIF.

- **The measure** (`app/FrameSharpness.h`, `edge_width_px`): how many pixels the
  sharpest of a frame's strong edges take to cross, at half size, along the
  wider of the two axes. Blur widens every edge, so the sharpest ones move with
  it; a sharp frame of softly shaded things still has narrow edges among its
  wide ones. Every edge counts, into a histogram, so the GPU copy
  (`blur/EdgeWidthGpu.h`, on the inference layer's device) gives the same
  number: it measures where the build has that device, and `SS_BLUR_CPU=1`
  measures on the host. `edge_width_test` holds the two together.
- **The rule** (`app/FramePick.h`, `PickRule`): blur is that width less the
  capture's own sharpest frames (the 10th percentile, plus 8%) in quadrature,
  so the threshold is a length in pixels of the frame as extracted. The
  percentile is over the whole capture wherever every frame is measured before
  the first is ruled on (`whole_capture`): photographs, ffmpeg's candidates, a
  sort, and the GUI's closing pass over what the built-in decoder ruled on as
  it went. Against only the frames so far, a clip that opens in motion calls
  its smear the lens; `spirula sam extract` still works that way. A frame past
  the threshold is left out, but never more than two in a row, so a bad
  stretch is thinned rather than cut. A frame nothing could be measured on is
  kept.
- **Similarity**: a 64-bit difference hash against the last frame kept; fewer
  than `n` differing bits is a duplicate. A camera standing still is not a bad
  stretch, so there is no cap on these. A frame with no hash is like no other.

`--skipped-dir <dir>` writes the frames left out there instead of dropping them,
and `--report <csv>` lists every chosen frame with its width, blur and verdict.

In the GUI, "Skip blurry frames" sits under the Frames to keep table and, while
it is on, shows its settings whatever Advanced says: the threshold in
pixels, the neighbour rule, the similarity threshold (part of the same switch),
whether to keep the skipped frames, and "Set by hand", which pauses the run
once the frames are out so the threshold is set in the **Sharpness** view while
looking at them, before anything is built on those frames. It pauses only where
every frame can still change sides -- not for a rig or a 360 video through the
built-in decoder. The same rule sorts a folder of photographs (camera folders
holding the same file names are a rig, judged and moved whole), and a finished
dataset can be sorted again by a tighter rule without reconstructing it:
docs/notes/dataset-rerun.md.

## ROS bags

A ROS 1 `.bag`, an `.mcap` or a rosbag2 folder is an input like a video:
`spirula rosbag <bag>` lists its topics, rates, clocks and what is wrong with
their stamps, and `spirula sam extract <bag>` writes each camera topic to its
own folder under `images/`, with every frame option a video has. The IMU and
GNSS go into one sensor log per topic under `sensors/`, beside a
`manifest.yaml` for `spirula sfm --manifest`: the reconstruction and the
camera tracker read them as they read a video's. Cameras triggered together
share their frame names and become a rig; a CameraInfo becomes the topic's
starting lens, an uncalibrated topic named as a fisheye (`fisheye`,
`t265`) starts as OPENCV_FISHEYE, and a 2:1 one named as a panorama
(`equirect`, `panorama`, `360`, `theta`) as an equirectangular panorama. Each
camera keeps its own model, so a bag of fisheye, pinhole and 360 cameras
reconstructs as one scene; in the GUI each has a row under **Camera / lens**.
With no IMU, an odometry topic's orientation stands in for one (a T265's
`/odom/sample`), and its positions give the metric scale where nothing else
does.

| flag | |
|---|---|
| `--topics /a,/b` | the camera topics written (default: every one that is not a drawn overlay) |
| `--imu-topic T` / `--gps-topic T` | a topic (odometry or a pose too), `auto` or `none` |
| `--no-bag-calibration` | ignore CameraInfo |
| `--no-bag-rig` | cameras triggered together stay separate cameras |
| `--sensor-dir D` | where the sensor logs and manifest go |
| `--topic-model T=M,...` | a camera's lens model by topic or folder (`pano=equirectangular`), for its track and the manifest |

A bag's raw LiDAR is followed into `lidar/<bag>.ply` and its track
(`--lidar-topic`, `--lidar-imu-topic`; `none` leaves it out), and with `--slam`
the camera is posed by it; a bag with a LiDAR and no camera is a scan of its
own, and several such bags with no pictures are merged into one cloud,
`lidar/merged.ply` ([notes/lidar-slam.md](notes/lidar-slam.md)). `--start` and
`--end` keep the same part of the LiDAR as of the cameras. Masking during extraction is not
offered for a bag; mask the extracted frames. The timing rules, the rig test
and the calibration conversion are in docs/notes/rosbag.md.

## E57 laser scans

Two ways in. On the GUI's dataset screen a laser scan (E57, LAS or PLY) is an
input like photos and videos -- **Add LiDAR scan...**, or drop the file: the
reconstruction runs, then is aligned with the scan (rotation, translation and
scale) and written as a COLMAP model whose seed points are the scan's, with
tracks; an E57 that carries photographs can be the only input.
[notes/lidar-alignment.md](notes/lidar-alignment.md) is that path.

`spirula e57 <scan.e57> [<folder>]` is the other: no reconstruction at all,
the scanner's registered images, poses and point cloud written straight out
as a Nerfstudio dataset. It is what the rest of this section describes, and
the scanner-pose half of it is what the dataset screen falls back to for
photographs its reconstruction cannot place (a tripod's cube faces).

Tested so far with scans from a Leica BLK360 tripod scanner and an XGRIDS
Lixel handheld scanner on macOS -- the two the camera conventions below were
measured on -- and from a Matterport Pro3 on Windows.

| file | from the scan |
|---|---|
| `images/` | each usable image's JPEG or PNG, copied byte for byte (PNG preferred when both are there) |
| `masks/` | an image's `imageMask`, when it has one: any non-zero pixel is kept |
| `transforms.json` | per-frame intrinsics and OpenGL camera-to-world, in full double precision |
| `sparse_pc.ply` | the point clouds of every scan, posed into one frame and thinned (or all of them, `--points all`); `double` coordinates, since a geo-referenced scan sits millions of metres from its origin |
| `depths/`, `normals/` | what the laser measured behind every pixel (below); `--no-depth` leaves them out |
| `gauge.txt` | `oriented 1`, `metric 1` (below) |

`data/E57Reader.h` is the reader, with no libE57Format and no Xerces behind
it. The XML section goes through `data/Xml.h`; the binary sections are read
through the 1020-of-1024-byte pages (the page checksums are not verified), and
the point records through the bit-packed bytestreams of the compressed vectors.
`bitPackCodec` is the only codec the standard defines, and a file naming any
other is refused. A value runs on from one data packet into the next, so each
field's chunks are concatenated rather than decoded packet by packet. Points
flagged invalid (`cartesianInvalidState` / `sphericalInvalidState` non-zero),
and points at exactly the scanner's origin, which writers use for empty cells,
are dropped. Colour is normalised by the scan's `colorLimits`, or failing that
by the field's own range; a scan with no colour is seeded grey from its
intensity. A scan whose fields are all constant is limited to 1,000,000
records because those records consume no bytes in the point stream.

### Which images become cameras

| representation | camera |
|---|---|
| `pinholeRepresentation` | `PINHOLE`, `fx = focalLength / pixelWidth`, `fy = focalLength / pixelHeight`, `cx = principalPointX + 0.5` |
| `sphericalRepresentation` | `EQUIRECTANGULAR`, when it covers the whole sphere (360 x 180 degrees, within 1%) |
| `cylindricalRepresentation` | skipped: the engine has no cylindrical camera |
| `visualReferenceRepresentation` | skipped: it carries no calibration |

An image without a pose, or without a JPEG or PNG, is skipped too, and the run
says which and why. `--no-pinhole` / `--no-panoramas` (two checkboxes in the
GUI) leave a kind out.

### The camera conventions, measured

The standard does not pin down the axes of an image's own frame, so they were
measured on real scans from two devices: a Leica BLK360 tripod scanner (pinhole
cube faces) and an XGRIDS Lixel handheld scanner (panoramas). Each file's
coloured points were projected into its images under all 48 signed axis
permutations, and the permutation whose colours matched the image was kept:

- **Pinhole**: the image frame is OpenGL's -- x right, y up, looking down -z,
  well clear of every other permutation on every image tested.
- **Spherical**: the centre column looks along +x, +z is up, and columns run
  clockwise seen from above. The margin is narrower, because the points come
  from one merged SLAM cloud, so the ones hidden from a panorama are projected
  into it too.
- **Principal point**: pixel centres on integers. Shifting the sample by half a
  pixel either way raises the error, so `+0.5` gives the engine's convention.

`e57_dataset_test` holds the parser and the engine's camera math to these:
through `transforms.json` and back, every camera puts a world point on the
pixel the E57 file has it at, to 0.002 px.

### The alignment check

Every conversion repeats that measurement on the file at hand, since another
exporter could read the standard differently. For each kind of image, six are
compared with the scan: the front-most points are rendered into a 320 px map of
each and the Pearson correlation of their colour with the photo's is taken --
exposure-blind -- under the assumed camera orientation and the 23 other turns
of its axes. Another orientation replaces the assumed one only when it
correlates 0.1 better and at 0.25 or more; the run then says so, and so does
the screen. On both devices' scans the assumed orientation won by a wide
margin, and `e57_dataset_test` feeds it a photo stored with OpenCV's axes and
expects it turned back. A scan without colour cannot be checked, and the run
says that too.

### Depth and normal maps

`app/ScanDepth.h` renders each image's depth from a draw of up to 40M points,
bucketed into 2 m cells so a pinhole face projects only the cells in front of
it. A point covers the pixels its share of the surface does -- the cell's
spacing, `edge / sqrt(count)`, at its range, at most 3 px either side -- so a
sparse surface still hides the one behind it; then a pixel much further than
its window's nearest is dropped and the small holes a sparse surface leaves are
filled from four or more neighbours on one surface (a straight edge has three,
so a silhouette does not creep into the sky). Normals are taken from that depth
with the engine's own stencil (`points_to_normal`), in the camera's OpenCV
frame, facing it.

`MapRenderer` draws them on the inference layer's device
(`scandepth/ScanDepthGpu.h`, Vulkan) when the build has that layer
(`SS_BUILD_SAM`) and 12 bytes a drawn point, 24 a map pixel and 512 MB to spare
fit its free memory: under 600 MB for the points and maps of a full 40M-point
draw. Otherwise, or once the device fails, they are drawn on the CPU; the log
says which, and `SS_SCAN_CPU=1` forces the latter. The two agree but for points
that single precision puts in the pixel beside: on four real scans at most
0.04% of pixels are drawn by one alone and 0.09% are over 1 mm apart.
`scan_depth_gpu_test` holds them together for every lens model. Timings are in
[the alignment notes](notes/lidar-alignment.md#speed-of-the-maps).

The maps are 1600 px on the long side, so every face of one camera shares a
size and batches without the trainer resampling across the holes. Depth is
16-bit millimetres, 0 where the scan says nothing (the sky, and anything past
65.5 m); a normal is `127.5 + 127.5 n`, black where there is none -- the two
"no ground truth" sentinels `spirula geometry` writes. Pinhole maps hold depth
along the optical axis and panoramas depth along the ray, and a dataset that
mixes them follows the trainer's own majority vote (`resolve_ray_depth`). The
normals are used by default (`normal_supervision_weight` 0.01); depth needs
`--depth-supervision-weight`, and the loss is scale-and-shift invariant, so
the laser's metres constrain shape rather than distance. `scan_depth_test`
checks a plane, a sparse patch in front of it and a sphere around a panorama.

On a tripod scan they improved the structure of held-out faces (SSIM) a
little and left PSNR where it was: those faces are limited by how few
viewpoints the stations give, not by the geometry.

A face has depth only where the scan has the surface: a cropped export, or a
face looking past the scan's reach, leaves the rest at 0.

### The frame

E57 is in metres by definition, and scanners level their frame: on both
devices' scans the floor and ceiling are flat in z to the centimetre, where a
frame tilted a few degrees spreads them over many. So `gauge.txt` says
`oriented 1` and `metric 1`, and the viewer takes +Z as up rather than guessing
up from the cameras -- which would be wrong here: a handheld scanner's panorama
camera leans by several degrees, and a tripod station can too.

### Seed points

A scan holds tens of millions of points, bunched around each station. They are
thinned to about `--points` (default 500,000, half the trainer's default
`cap_max`, so the densifier has room to add detail), one per occupied voxel.
`--points all` ("Use every point") keeps them all, 27 bytes each on disk; the
trainer still keeps at most `cap_max` of them, drawn at random.
Each voxel keeps the mean of its points, and the voxel edge is found by
bisection so the count lands within 2% under the target. What is thinned is a
uniform draw of eight times the target (at least 8M points, at most 40M), which
bounds the memory.

Voxels rather than a random draw, because a random draw keeps the density
bias: most of a terrestrial scan's points are within a few metres of a station.

### Masks

`spirula e57` writes an image's `imageMask`, when it has one, to `masks/`.
On the dataset screen the scan's photographs are inputs of their own, masked
like any other photo folder.

### What a scan does not give you

- **The tripod.** The downward face of a tripod station can be a black disc where
  the scanner painted out itself and the tripod, and nothing in the masking
  stack targets a fixed region in some images only. The correction editor's
  propagate can copy one hand-drawn disc to each downward face.
- **The sky.** An upward face is sky with no points behind it. With the default
  black background the trainer paints it with bright splats close to the
  station, which then hang in front of every other face of that station;
  `background_mode skybox` (a learned skybox) is the setting for outdoor scans, and
  by far the larger gain on held-out faces.
- **Viewpoints.** A station is one centre of projection for all of its faces,
  so a tripod scan has as many viewpoints as stations -- far fewer than a
  walk-around video gives -- and a held-out face is a view nothing near it was
  trained on.

## Preprocessing tools

`reference/scripts/` holds standalone Python utilities that produce these
layouts: frame extraction with blur skipping, COLMAP/GLOMAP driving,
Metashape conversion, downscaling, undistortion, masking (including a SAM2
GUI), monocular depth/normal prediction, and raw conversion. See
`reference/scripts/README.md`. These are *preprocessing*, separate from the
training data path, and stay on the Python side.

`reference/scripts/batch_process_data.bash` needs a COLMAP vocabulary tree; set
`SS_VOCAB_TREE` to its path.

## Benchmarking

`reference/python/benchmark.py` drives multi-scene runs over standard
academic sets (Mip-NeRF 360 `360_v2`, ZipNeRF) by calling `spirula train`.
Dataset roots are passed as arguments — no paths are hardcoded. **Each scene runs in its own subprocess**: the engine is
a process-global singleton, and running several scenes in one process leaks
state between them and silently degrades metrics.

## Do not hardcode local paths

Dataset locations belong in arguments or environment variables. See the
"Do not commit" section of [`../AGENTS.md`](../AGENTS.md) and
`tools/check_private_paths.sh`.
