# Aligning a reconstruction with a laser scan

A laser scan (E57, LAS or PLY) is an input of the dataset screen, next to
photos and videos, and there may be several. The reconstruction runs as
usual; then `spirula lidar` moves it into the scans' frame with a similarity
-- rotation, translation and scale, any extrinsics -- and writes it back as
one COLMAP model whose seed points are the scans', each with a track of the
images that see it. Depth and normal maps are rendered from the scans in
place of the monocular geometry step. When the scans' own photographs are
the only images, no reconstruction runs at all (below).

Code: `data/PointCloudFile.h` (the reader), `app/LidarAlign.h` (the fit and
the scans' frames), `app/LidarDataset.h` (the dataset),
`app/cli/lidar_main.cpp` (`spirula lidar`), `app/gui/LidarStep.h` and
`app/gui/LidarSources.cpp` (the GUI).

## The pipeline

```
scan.e57 ──► photographs + their scan poses ─┐   (anchors.json)
scan.las ──► views rendered from where the   ├─► SfM ─► spirula lidar ─► sparse/0 in the scan frame
             scanner stood (no photographs)  │          (fit, merge,        + depths/ normals/
photos / videos ─────────────────────────────┘           seeds, tracks)
```

1. **Anchors.** An image whose pose in the scan frame is known. They come
   from the scan's own photographs (`extract_e57_anchors`), or, for a scan
   that has none, from views of the scan rendered where its scanner stood
   (`render_anchor_views`: E57 scan poses, a PLY `camera` element, or a
   `<name>.trajectory.las` beside the cloud, one position every 2 m). They
   are recorded in `<dataset>/lidar/anchors.json` (OpenCV camera-to-world in
   the frame of the file named by `scan`, plus the COLMAP camera for
   photographs). In the GUI, photographs become inputs of their own under
   `lidar/photos/`, so they are imported and masked like any other photo
   folder; rendered views are written straight into `images/scan_views/`
   after the frames step -- for a scan without photographs, unless another
   scan in its frame has them.
2. **SfM** runs over everything, except when the scans' photographs are the
   only images and the scans share a frame by their files (below): then they
   keep the scanner's poses and the step is `--scanner-poses` directly ("Use
   the scanner's camera poses as they are", on by default; untick it for a
   scanner whose camera poses are worse than a reconstruction would be). A
   reconstruction that fails is not the end of a run whose scan has
   photographs either: those keep the scanner's poses.
3. **The fit, per model** (`sparse/0`, `sparse/1`, ...): each model with an
   anchor is fitted on its own, so a capture that fragments still lands whole.
   - Rotation: the chordal mean of `R_scan R_model^T` over the anchors that
     agree with the best-supported one to 3 degrees.
   - Scale and translation: RANSAC over pairs of anchors standing further
     apart than the inlier tolerance, then least squares with the rotation
     held. Anchors that all stand in one place (one station's faces) leave the
     scale open, and it comes from the scan's depth (`scale_from_depth`): the
     median, over the model points the anchor images see, of the scan's range
     along each point's ray over the model's. ICP from a guessed 1 lands
     wherever it lands, unchecked.
   - Point-to-plane ICP of the model's points (tracks of 3+) against the scan
     thinned to 2M points: a 7-parameter Gauss-Newton step, Geman-McClure
     weights whose sigma shrinks from 3x the median distance to
     max(1.5 voxel, 1 cm, 3 MAD). Refused when it moves the anchors further
     than 5% of their spread (and 5x their own disagreement).
4. **One model** in the scan frame: the models merged with fresh ids, rendered
   views dropped, and every scan photograph the reconstruction did not place
   added at its scanner pose. An image whose own points mostly miss the
   scan's surface (under half within 5% + 20 cm, of 20 or more with scan
   depth behind them) is left out after the maps are rendered: the
   reconstruction misplaced it, and the fit cannot move part of a model.
5. **Seeds with tracks.** The scan thinned by voxels to `--points` (500k).
   For every image the scan is rendered into a 1600 px depth map through the
   image's real lens (the parser's camera, distortion included); a seed is
   *seen* by the image when it lies on that depth to 3% + 5 cm. Each seed
   keeps 12 of the images that see it, chosen by a hash so they spread and a
   rerun keeps the same ones; their pixels are appended to `images.bin` as
   observations. The model's own points survive only where the scan has
   nothing (the majority of their observations land on a pixel with no scan
   depth): sky, and what is past the scanner's range.
   A scan without colour (XGRIDS' LAS is point format 1) takes its colours
   from the photographs, through the masks.
6. **Depth and normals** from the same maps: 16-bit millimetres and
   `127.5 + 127.5 n`, ray depth when most cameras are split into faces
   (`resolve_ray_depth`'s vote), as PR 101's E57 converter wrote them. They
   are blank wherever the image's mask takes it out (to the edge of every map
   pixel a masked pixel touches), and no scan point is seen through a masked
   pixel: a passer-by in front of a wall is not given the wall's depth.

## Several scans

Scan files are in one frame when their files say so: `scans_share_frame`
holds them to it when no two put a scanner in one place and at most one has
no station of its own (a registered export like Oxford's 19 RTC360 files
places every setup apart; two mobile scans, or two unregistered setups at
their own origins, do not). `--scan-frames shared|separate` overrides it.

Files that are not are placed through their images, before the fit:

1. `group_scan_frames`: in each model, the scans whose anchors one anchor fit
   holds (a majority of each scan's) are in one frame; the rest are fitted
   again. Scans no model saw are left out, unless all the others turned out
   to be in one frame -- then nothing says they are not, and they join it.
2. The frame with the most registered anchors is the dataset's. Each model
   is fitted to that frame's anchors and clouds alone (anchors, then ICP).
3. `place_frames`: every other frame through the fitted model holding most
   of its anchors, at that model's scale -- so the move is rigid, as two
   metric scans are related. Clouds and anchors are moved into the first
   frame, and the run goes on as for one scan. `lidar_alignment.json`'s
   `scans` records where each cloud went.

**Without a shared picture.** A bag's raw LiDAR followed on its own
(lidar-slam.md) leaves a cloud with a track beside it (`<name>.poses.txt`)
and, where a camera rode with it, the anchors of that camera's pictures
(`<name>.anchors.json`). Photographs or a video taken apart from it share no
picture with the scan, so nothing anchors their model. Then:

- A model with no anchor is placed by its shape (`fit_by_shape`,
  `sfm/lidar/ShapeFit.h`): its points with three views or more against the
  scan's surface, both levelled, over yaw and scale, then the ICP above.
  `gauge.txt` narrows the scale to 15% either way when the model is metric.
  A placement stands only when one is clearly ahead; otherwise the model is
  dropped as before.
- A followed cloud none of whose pictures is in any model is a frame of its
  own. It is placed through a model both it and the first frame took (the
  model's own fit to each), else cloud against cloud at scale 1, and then
  settled rigidly on the first frame's surface (`settleRigid`).

`sparse/0/gauge.txt` says `oriented 1`, `metric 1`.

## Watching it

The placing is recorded as it goes: `app/AlignRecorder.h` takes a sample of
each scan (300k points in all) and of each model (120k), and every step into
`app/AlignLive.h` -- the best placement at each scale the shape sweep tries,
each candidate it settles (every 4th iteration), the anchor fit, each ICP iteration, a scan
placed against another -- with every sampled point's distance to the scan's
surface in a byte, 1 mm to 10 m on a log scale. The fits only report through a
callback, so a run is bit-identical whether it is watched or not.

The run pane's "Alignment" tab (`app/gui/AlignView.h`) draws it: the scan
dimmed, the cameras' points larger and coloured by that distance, a histogram
of it as the legend, and its median per step as a curve over the slider. An
anchored fit is over in under a second, so the tab plays the steps at a pace of
its own (8 a second, 12 s at most) and the pane stays on it until they are
through, while the depth maps already render. The distance is point to plane
beside a scan point and to the nearest point elsewhere, so what the scan does
not cover reads as far: a good placement still has a red tail.

`lidar/alignment.steps` keeps the steps of the alignment `sparse/0` is, by its
signature, for a dataset opened again; an alignment that failed is only in the
run that made it.

**Files.** The completed model is renamed from `sparse.lidar_tmp/` to
`sparse/0`. Depth and normal maps are written in place and can be incomplete
after cancellation; rerun with `--overwrite`. The numbered input models are
moved to `sparse_unaligned/`, where a rerun reads them. If a new reconstruction
takes their place, the older originals move to the first free `sparse_unaligned.N`.
A run holds `sparse.lidar_lock` in the dataset; a second run on it is refused.
The reconstruction's own points, in the scan's frame, are kept as
`lidar/sfm_points.ply`: the trainer's Starting points offers them beside the
scan's. A model written flat into `sparse/` (an export's) is read where it is and
never touched; `sparse/0` goes beside it, and the parser prefers it. A model
it cannot read (COLMAP text) is refused and left alone.
`sparse/0/lidar_alignment.json` holds the transforms, an input signature (a
rerun with the same inputs is skipped), and checksums of the model files
it wrote. Touching or copying the result does not make it look like a new
reconstruction; changing any byte of it does. If a legacy marker records only
size and modification time, a matching size with a different time stops the
run before it writes anything.
Models that share images (the mapper allows 20) keep each image once, in the
larger model. A reconstruction that fails in the GUI runs the step with
`--scanner-poses`, so an earlier run's model is not taken for it.

## Formats

- **E57**: PR 101's reader. Scan poses are stations when there are several or
  one is not the identity (a mobile scan's single pose says nothing).
- **LAS** 1.0-1.4, point formats 0-10, uncompressed. Colour is 16-bit by the
  standard but writers disagree on scaling, so the shift is taken from 64
  spans of the file. LAZ is refused with a message.
- **PLY**, ascii or binary, streamed. A `camera` element (PCL, ETH3D) gives
  the scanner's position; NavVis writes one at the origin, which is where its
  walk began. Dropped on the dataset screen, or together with
  photos, videos or other scans, a PLY whose header is neither a splat's nor
  a mesh's is a scan; alone anywhere else it opens in the viewer. A splat's
  PLY is refused as a scan from "Add LiDAR scan..." and the path box too, with
  the reason: it is a finished reconstruction, with its colour in `f_dc_*`
  and no scanner position, so no view of it is rendered and the run would
  end in "No model could be aligned" (an LCC Studio `ply-result` export is
  one).
- **XGRIDS** (LCC Studio `developer_data/`): `raw/` (the original fisheye and
  OpenCV lenses) and `perspective/` (pinhole crops) are COLMAP datasets in the
  LAS's frame. `nCore_data/` holds the same two under `colmap/`, with the LAS
  under `lidar/`. Both are found by layout, so a renamed copy works too.
  "Add dataset..." or a drop of the export, either of the two, or a folder
  inside one takes `raw/` in place, adds the LAS, ticks "already in the
  scan's frame" (`--mode keep`) and reads its masks flipped: they are white
  where the operator is.

## Measurements (2026-10-04, RTX 5070)

| capture | anchors | anchor fit | after ICP | notes |
|---|---|---|---|---|
| FJD Trion P2 E57 (51 panoramas) + X5 `.insv` every frame (224) | 51 photos | 0.16 deg / 3.5 cm | 1.3 cm to the surface | 62 s, 1.3 GB, 275 depth maps |
| FJD LAS (no photos) + the same `.insv` | 7 of 32 views on `trajectory.las` | 0.16 deg / 1.1 cm | 0.8 cm | insv poses within 2.2 cm / 0.19 deg of the row above |
| ETH3D courtyard, DSLR + merged FARO PLY (no photos) | 32 of 32 views | 0.14 deg / 2.0 cm | vs ground truth 3.0 cm / 0.11 deg | best rigid fit of that model: 3.2 cm |
| ETH3D office, same | 12 of 32 views | 0.24 deg / 1.1 cm | vs ground truth 1.0 cm / 0.45 deg | best rigid fit of that model: 0.75 cm / 0.52 deg |
| Leica BLK360 E57 alone (30 faces) | SfM 0/30 | -- | -- | every face at its scanner pose; 76% of seeds tracked |
| Matterport lobby E57 alone (54 faces) | SfM 2/54 | 0.11 deg / 1.1 cm | -- | 52 at scanner poses; 84% tracked |
| XGRIDS export (2138 images, LAS 83M points) | -- (`keep`) | -- | -- | 9 min 22 s (17 min 50 s before the LOD below), 2.8 GB |
| Oxford Spires: 525 handheld images + 19 RTC360 E57s (108 faces, 462M points) | 26 of 108 faces | 0.59 deg / 36 cm | 12.8 cm | 82 faces left out (below); handheld images' colour correlation with a station's scan 0.58, the dataset's own reference poses 0.08 |
| Oxford Spires: the 19 E57s alone, GUI (2026-10-05) | -- (scanner's poses) | -- | -- | no SfM; 108 of 108 faces, 84% of seeds tracked, 46 s for the step |
| NavVis M6 (LaMAR HGE session): 1884 rig images + its 127M-point PLY, GUI (2026-10-05) | 6 of 16 views, all at the one `camera` | scale from depth 24.875 (best Sim3 to the truth: 24.849) | 2.7 cm | model 1 (539 images) half misplaced by the SfM: 206 of its 253 wrong images left out, none of its 280 right ones; the kept are 1.9 cm from the session's poses (median). Model 0 (1046, consistent) has no anchor and is lost |
| FJD LAS + a copy turned 35 deg and moved 8 m, as PLY, with the insv model (2026-10-05) | 4 + 3 of 32 views | 0.30 deg / 2.3 cm | 0.7 cm | the copy placed through its 3 views to 0.36 deg / 4.9 cm of the truth |

**Partitioning** the XGRIDS export into four (`spirula partition split
--parts 4`): with the export's own SfM tracks (64k points) the view graph is
159 pieces and no split is made; with the scan's points and their tracks
(527k, 1.27M covisible camera pairs) it splits into 4 parts with 32% of the
covisibility cut, in 4.5 s.

**The scanner's own poses on FJD**: the 11 X5 panoramas in the second E57,
reconstructed with the insv frames and aligned by the 51 internal-camera
anchors only, land 2.0 cm / 0.32 deg (median) from the poses FJD recorded for
them -- its camera-to-scanner calibration is sound.

**Training** (7k steps, every 8th image held out, the FJD E57 + insv dataset):
held-out PSNR 17.27 / SSIM 0.533 with the scan's seeds, normals and depth,
17.37 / 0.526 with the same images on the unaligned SfM model and its own
points -- within this capture's run-to-run noise (about 1 dB).

Pose truth for FJD: SfM of the 51 panoramas alone agrees with their E57 poses
to 0.15 deg / 2.2 cm (measured 2026-09-28), and the photo-anchored and
LAS-anchored routes agree with each other as above. Overlays of the scan's
colours on insv frames line up (AC unit, pipe, brick courses).

## Speed of the maps

Ryzen 7 7800X3D (8 cores) and RTX 5070, 2026-12-27; the whole of `spirula lidar`
or `spirula e57`, or its map stage alone. "Before" is the renderer the CPU
column still matches bit for bit.

| Scan | Views | Before | CPU | GPU |
|---|---|---|---|---|
| ROS bag, 7M points, two fisheyes, whole run | 438 | 81 s | 33 s | 20 s |
| XGRIDS LAS, 83M points (40M drawn), map stage | 2138 | 534 s* | 185 s* | 44 s |
| FJD E57, panoramas, whole run | 51 | 9.7 s | 6.5 s | 5.3 s |
| Matterport E57, pinhole, whole run | 54 | 13.9 s | 9.3 s | 8.4 s |

\* projected from the first 174 and 291 views.

One view of the first two takes 1.4 and 1.9 ms on the RTX 5070, 19 and 32 ms on
that CPU's integrated GPU, and 196 and 356 ms on one core (692 and 1322 before).
On a GPU the PNGs are then most of the time, so they are written with the Sub
filter at deflate level 1: 87 ms for a pair where Paeth at the default level took
281, and 4% fewer bytes over the ROS bag's maps.

On the CPU the gain comes from drawing cells near to far, so that most points
lose to a nearer one before the lens's fold test; from culling cells by the
lens's own field of view; and from unprojecting the pixels once a camera instead
of once a view.

## What was tried

- **Centres-only Umeyama** on the anchors: 1.9 deg off the anchors' own
  rotations on the FJD walk, which is nearly a line -- the rotation about it
  is free. Pose-based (rotations first): 0.16 deg. Kept the latter.
- **The misplaced-image check's tolerance** (NavVis model 1 against the
  session's poses; FJD's two runs, all placed right): 3% + 5 cm, the seeds'
  test, drops 216 of 253 wrong images but 5 of FJD's 15 right ones (its X5
  cloud is sparse); 5% + 20 cm at half drops 206 and no right one anywhere.
  Spreading "misplaced" along covisibility found 10 more; not kept.
- **ICP convergence basin** (ETH3D courtyard, from the ground-truth Sim3
  perturbed): converges from ~5 deg / 10% scale / 10% of the scene's size,
  fails at ~10 deg. Anchors land well inside it; ICP alone from nothing does
  not.
- **Rendered views inside the SfM bend it.** With 32 renders in the
  reconstruction, the best rigid fit of the DSLR cameras to ground truth is
  3.2 cm (courtyard) and 0.52 deg (office), against 1.0 cm / 0.08 deg for the
  DSLR images alone. Using the renders only to place the model, then moving
  a photos-only model there (by shared cameras) and running ICP: 0.86 cm. Not
  done in the tool: it needs a second SfM, or the renders localized into the
  first. **Bundle-adjusting the joint model again without the renders** (`sfm
  ba`, Huber) does not help (3.04 cm / 0.42 deg): it stays in the same basin.
- **Refining an XGRIDS export with ICP** (`--mode refine`): moves it 0.38 deg,
  3 cm, scale 1.0004. Whether that is better cannot be told: the LAS has no
  colour, and intensity against the photographs correlates at 0.23 either way
  (better in 22 of 43 images). `keep` is the default for exports.
- **Oxford's 36 cm is anchor noise, not drift.** Faces of one station share
  an optical centre, yet the SfM placed them up to 0.5 m apart: they matched
  the small handheld images with 23-810 points each. A per-camera rigid ICP
  of each camera's neighbourhood against the scan (prototype) found nothing
  to correct (1 mm median). So the photographs the reconstruction did not
  place are put at their scanner poses only when the anchors agree with the
  fit to 5 cm and 0.5 deg; otherwise they are left out and the run says so.
- **Level of detail in the depth renderer**: a cell whose points are closer
  than 0.7 px is drawn from every k-th point. Maps are identical on FJD
  (median difference 0 mm, 0.15% of pixels over 5 cm).

## Not done yet

- **A model with no anchor** is now placed by its shape (above), which needs
  walls or other upright structure seen by both and fails in a place that
  looks the same turned or shifted. On NavVis the views at the PLY's one
  camera registered only into the second model; the largest (1046 images, 99%
  of it held by one similarity to the truth) was dropped, and has not been
  tried again. The check against the scan also keeps 47 of NavVis's misplaced
  images: a chunk whose points land on a surface, only the wrong one.

- **Registering clouds to each other** is done for followed bag clouds only
  (above). A static scan in a frame of its own is still placed only through
  its images in the reconstruction, to their accuracy; one whose images the
  reconstruction did not place is left out. The model's own ICP afterwards
  moves the model, not the frames placed through it.

- **Refinement from the scanner's poses as priors** (the popular request):
  `anchors.json` is already the per-image pose file it needs. It would be a
  `PriorSource` (`sfm/core/PriorSource.h`) giving each anchor a `PriorCentre`
  and `PriorRotation`, so the poses constrain BA rather than only placing the
  result; TLS cube faces, which SfM cannot reconstruct alone, are where it
  matters.
- Localizing rendered views into a photos-only model (above), and a BA with
  the scan as a constraint (model points pulled onto its surface), which would
  also correct the reconstruction's own drift rather than only its pose.
- A colourless scan cannot render useful views (intensity is not what a photo
  sees), so it needs photographs or `keep`.
- The COLMAP engine of the dataset screen does not run the step.
