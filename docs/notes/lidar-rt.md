# LiDAR-RT range supervision

Use measured ranges to constrain Gaussian geometry during RGB training.
A scan has its own viewpoint. It can update surfaces outside the current
camera's field of view. This option does not generate image depth maps or
register two coordinate systems.

## Input

Start with a COLMAP dataset. Cameras, seed geometry, LAS returns and sensor
origins must share **one world frame in metres**. Apply any registration
and scale correction to all relevant inputs before training. An arbitrary
monocular SfM scale will give incorrect gradients.

```text
dataset/
  images/
  sparse/0/
  lidar/
    map_remov.las
    poses.csv
  depths/             # only needed for combined supervision
```

* Provide uncompressed LAS with GPS time (point formats 1, 3–5 or 6–10).
  XYZ must be world coordinates. A PLY, an untimed LAS or a trajectory alone
  lacks the measurements needed to reconstruct the rays.
* Despite its extension, the trajectory is whitespace-separated. Each row
  contains `timestamp x y z qw qx qy qz`. Use increasing timestamps in seconds
  in the same time base as LAS GPS time. Blank lines and `#` comments are OK.
  XYZ gives the laser origin. World-space returns already determine directions,
  so orientation is parsed but does not rotate the points again.
* Each return must have a unique nearest pose within 0.5 microseconds.
  A scan uses a **shared timestamp**. Distinct LAS timestamps cannot map to
  the same pose. Per-point firing times need preprocessing. There is no
  interpolation, deskewing or automatic estimation of a sensor time offset.

## Training

In Train → Basic options → Depth supervision, select LiDAR-RT or Image depth
+ LiDAR-RT. The default Image depth keeps existing settings, including a
zero image depth weight. Set the LiDAR directory, rays, weight schedule and
loss. The preview shows the resolved step ranges and weights. Find filenames,
distance limits and sampling under All options → Geometry.

```sh
build_cuda/spirula train 3dgs --data /path/to/dataset \
  --depth-supervision-source lidar_rt --lidar-dir lidar \
  --lidar-num-rays 4096 --lidar-min 0.2 --lidar-max 30 \
  --lidar-loss-mode log_l1 --lidar-supervision-weight 0.25 \
  --keep-viewer-alive 0
```

For combined training use `--depth-supervision-source both --load-depths 1
--depth-supervision-weight 0.05` with usable image depth maps. The GUI
initializes a zero image depth weight to 0.05 when selecting this mode.
LiDAR-only range supervision leaves RGB active and disables the image depth
term. The image depth format and ray/Z-depth settings only affect image maps.

## Sampling and objective

1. [LidarRays](../../src/data/LidarRays.cpp) indexes valid return spans
   in a sequential scan. Each active update samples a scan uniformly, then
   up to `lidar_num_rays` returns without replacement. The pose timestamp
   defines each scan. All matching spans contribute, even across file read
   boundaries or when other timestamps are interleaved. The seed is
   `lidar_sample_seed + step`. The default range is 0.2–10 m, with a 0.2 m
   near clip. A ray starts at the centered, scaled origin and points toward
   the world-space return. Its measured length stays in metres.
2. [EngineLidarRt](../../src/engine/EngineLidarRt.cpp) selects hardware or
   software traversal. The [shared geometry](../../src/shaders/lidar_rt.h)
   defines the elliptical plane of the two widest Gaussian axes.
   With local coordinates in standard deviations, alpha is
   `min(0.99, sigmoid(logit) * exp(-0.5 * (u² + v²)))`. Ignore contributions
   below 1/255. Traverse in increasing distance and stop before transmittance
   would drop below 0.0001.
3. Predicted range is `sum(T * alpha * t) / relative_scale` in metres, with
   T the incoming transmittance. No normalization by accumulated alpha is
   applied. A miss contributes the measured range as error and generates no
   geometry gradient. Minimize weighted mean absolute error (`l1`) or weighted
   mean `log(1 + absolute_error)` (`log_l1`). The latter reduces outlier influence.
4. Backpropagate into means, normalized rotations, log scales and opacity
   logits before the optimizer runs. Hits also supply an angular footprint
   for scale-agnostic updates. Optical appearance still comes from RGB.

The sampling sequence differs from NumPy's. For a given native seed and step
the same rays go to either backend. The GPU traversal and reduction order
can introduce small floating-point differences.

## Two-phase weight schedule

The GUI and CLI count steps from 1. By default, the first 40% of training
uses a fixed weight of 0.9. The remaining steps follow a cosine curve from
the same weight to 0.001. With 30,000 steps and the example weight of 0.25
above, steps 1–12,000 use 0.25 and steps 12,001–30,000 go from 0.25 to 0.001.

| Setting | Default | Meaning |
|---|---:|---|
| `lidar_supervision_weight` | 0.9 | Fixed weight in phase 1 |
| `lidar_supervision_stop_iter` | 0.4 | Fixed steps or fraction of training. A nonpositive value or a count at least as long as training keeps the weight fixed. |
| `lidar_supervision_weight2` | -1 | Phase 2 start. A negative value inherits phase 1. Set 0.1 for a jump to 0.1 at the transition. |
| `lidar_supervision_weight2_end` | 0.001 | Minimum, capped at the phase 2 start. A zero weight skips tracing. |
| `lidar_supervision_decay_iters` | -1 | Decay steps or fraction of training. -1 uses all remaining steps. 0 switches LiDAR off after phase 1. |

Fractions strictly between 0 and 1 are rounded to the nearest step, with at
least one step. The last decay step reaches the minimum and holds it until
training ends. A single decay step uses the minimum. Explicit settings from
older presets remain in effect. Change a saved cutoff of 60000 to 0.4 to
enable decay in shorter runs.

The schedule follows global training steps, including on resume. The GUI
and CLI report the weight for LiDAR updates (`lidar_weight`). Increasing
`lidar_update_every` from 1 skips the entire LiDAR pass between updates
without stretching the schedule.

## OptiX on CUDA

With the SDK headers present, the CUDA build embeds a range-only OptiX
program as PTX. CMake looks under `OPTIX_ROOT` and `OptiX_INSTALL_DIR`.
Alternatively, provide the directory containing `optix.h` explicitly.
The tested configuration uses CUDA 12.8 and OptiX SDK 7.7.

```sh
bash build_develop.bash -DSS_BACKEND=cuda -DSS_BUILD_SAM=ON -DSS_BUILD_SFM=ON \
    -DSS_LIDAR_OPTIX=ON -DSS_OPTIX_INCLUDE_DIR=/path/to/optix/include
```

The configure log prints `LiDAR-RT: OptiX enabled` when the headers were
found. At runtime the app loads the driver's OptiX library on the first
active LiDAR update. The GUI reports `OptiX BUILD` for a rebuild,
`OptiX UPDATE` for a refit and `BVH` for software traversal. CLI metrics
`lidar_optix` and `lidar_bvh_rebuilt` are 0 or 1 on active steps.

* The CUDA [geometry kernel](../../src/kernels/loss/LidarRt.cu) emits one
  enclosing triangle per Gaussian. Invisible splats collapse to degenerate
  triangles to keep primitive indices stable. Final acceptance and distance
  use the analytic Gaussian plane and alpha cutoff.
* The [OptiX pipeline](../../src/backend/cuda/optix/LidarOptix.cpp) refits
  the persistent acceleration structure when only the geometry changed. It
  rebuilds after a device, buffer, count, reset or densification epoch change,
  including relocations that leave the splat count unchanged.
* [Ray programs](../../src/backend/cuda/optix/LidarPrograms.cu) gather
  candidates. CUDA sorts by distance and ID, reusing the sorted hits and
  forward transmittance for backward. The short and long kernels handle up
  to 256 and 2048 candidates respectively, subject to a shared 128 MiB
  candidate budget. Overflow triggers an exact hit filter, then ordered
  replay if needed. No hit is discarded to fit the cache. Heavy overlap can
  still be expensive.
* Vulkan, CUDA builds without the SDK and machines where OptiX initialization
  fails use a Morton-ordered software BVH. Neither backend requires Python
  or a Torch extension. Set `-DSS_LIDAR_OPTIX=OFF` to omit OptiX at build time.

For a comparison on an OptiX build, launch separate processes with
`SS_LIDAR_TRACER=software` or `SS_LIDAR_TRACER=optix`. The latter surfaces
initialization errors. `SS_LIDAR_BVH_MODE=rebuild` forces a fresh OptiX build
each active step. Leave both variables unset for automatic selection and
refitting. Check performance with matching rays, weights, seed and update
interval and account for first-use driver compilation.

## Checks

The training log reports indexed scans, weighted `lidar_loss`,
`lidar_mae_m` including misses, `lidar_hit` as a fraction and actual
`lidar_rays`. On an active update the log includes the selected trajectory
timestamp (`lidar_pose_time`) and matching LAS timestamp (`lidar_gps_time`) in
seconds. The GUI shows both timestamps for the latest update. Different steps may select
different scans. Compare fixed scans or held-out data to judge quality.
If few rays hit, check the world frame, metric scale, scan times and seed
coverage before increasing weights. A large range weight can dominate RGB.

Build with `SS_BUILD_BACKEND_TESTS=ON` for `lidar_rays_test` (LAS, sampling,
trajectory and schedule), `lidar_rt_parity` (analytic examples, divergent
traversal, many layers and finite differences) and `pca_reg_step` (off-camera
optimizer updates with and without PCA).
