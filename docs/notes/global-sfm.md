# Experimental global SfM mapper

`spirula sfm auto IMAGES/ -o WORKSPACE/ --mapper global` selects the global
initialization. `spirula sfm map` accepts the same option for an existing
feature and match database. The usual finishing, gauge and export stages follow.

The mapper starts from the supplied or matching-stage camera calibration, then
fits unknown pinhole focal lengths jointly over fundamental matrices re-estimated
from verified correspondences. Fixed focal priors are held constant. It skips
the incremental seed search and trial reconstruction, except for a fisheye
without a supplied focal, which view-graph calibration cannot refine. The incremental
correspondence graph and per-feature mapping state are allocated at refinement,
after global initialization has released its temporary buffers.
Relative poses are re-estimated using those intrinsics: pairs use the calibrated
five-point essential solver when both cameras are calibrated and seven-point
otherwise. Here, "calibrated" includes supplied or EXIF focal priors, spherical
cameras, and focals estimated from the matches by view-graph calibration, not
only exact intrinsics. (`sfm-quality-experiments.md` advised against EXIF-based
five-point activation for verification and seeding; global relative-pose
estimation uses it after view-graph calibration.) Rotation averaging
initializes from a spanning forest ranked by triangle consistency and inlier
count, then solves L1 regression through ADMM followed by Geman--McClure IRLS over coupled
geodesic updates and rejects inconsistent edges. Components are solved
independently.

Accepted matches must also pass cheirality and a minimum pairwise parallax test.
They are joined into multi-view tracks. Nearby features from the same image are
reduced to the one supported by the most matches; more distant conflicts are
split through a quality-ranked forest. After positioning, observations inconsistent with the
estimated rays and tracks with insufficient triangulation angle are removed.
The angular threshold is 1 degree with a focal prior and 2 degrees without one,
matching the corresponding GLOMAP filtering stages.

The Vulkan positioning solver minimizes a robust camera-ray cost over camera
centres, points and a positive scale per observation. It uses LM and an implicit
conjugate-gradient solve, with a fixed frame centre until absolute centre
factors free the translation gauge. An observation scale is fixed when neither
calibrated rig baselines nor metric centre factors set it. After an initial
visual solve, GPS and absolute sensor factors are fitted in that model gauge and
solved as robust, anisotropic centre constraints; the CPU reference and Vulkan
implementation use the same factors. Schur complements eliminate both
observation scales and 3D points (each 3x3 SPD block inverted per point), so
PCG runs only over camera centres with a 3x3 block-Jacobi preconditioner on the
camera Schur diagonal, reducing per-point scratch from 108 B to 48 B and
cutting PCG vector/reduction traffic to `3 * cameras`. Per-observation and
vector operations run on the GPU in fp32 using unit-direction projection to
avoid small-damping cancellation; camera contributions are reduced
cooperatively, while each point is accumulated by one thread. Conjugate-gradient
reductions and convergence checks run on the GPU; indirect dispatch suppresses
post-convergence PCG kernels, while the host controls the outer LM iterations. A
double-precision CPU reference is used in tests. The resulting `Reconstruction`
is passed to the existing bundle adjustment, assembly, recovery and export.
Each initial refinement round runs BA with frame rotations fixed, followed by
joint BA; both stages retain the available pose priors.

This is an experimental implementation, not a port or a validated equivalent
of GLOMAP. Its current limits matter when choosing a test capture:

- Large-scene validation is limited to the capture comparison below and synthetic
  tests. The GPU solver runs in fp32; extreme ill-conditioning or very large
  scenes may still benefit from mixed fp64 refinement.
- Calibrated five-point relative-pose estimation is slower than seven-point: on
  four timed captures (before restoring the original refit, which cuts 20--31%
  off the stage), the stage took 8--25x longer and whole mapping runs 14--44%
  longer. Very large captures have not been timed yet.
- View-graph calibration only adjusts focal length for pinhole-family cameras;
  it has not been validated on real captures or against GLOMAP. Planar and
  panoramic pairs use rotation-only RANSAC first, then calibrated homography
  decomposition and cheirality to recover a translation when rotation-only
  support is insufficient.
- Rotation averaging currently runs on the CPU. It accepts unary gravity priors
  (yaw-only root anchoring with `PriorSource::declaredUp`, fail-closed consensus
  gating, and fixed-rig projection); pre-mapping IMU gravity from
  `TelemetryPriors` is not wired yet.
- Wrong bridges without cycles cannot be detected by rotation cycle checks;
  repeated structure and long, weakly connected sequences need real-data tests.
- A track with distant conflicts is split by a quality-ranked forest that keeps
  one feature per image. The union-find state is compacted to matched features;
  temporary endpoints and links still scale with all verified inliers.
- Fixed, supplied rig extrinsics constrain rotation averaging and positioning;
  known baselines set scale in the supplied extrinsics' units. IMU relative
  rotations can add missing rotation-graph edges, while absolute centre factors
  from GPS or another sensor constrain a second global-positioning solve.
  Refinable rig extrinsics and real GPS/IMU captures have not been validated
  end to end.

The `sfm_global_*`, `sfm_rotation_average_test` and
`sfm_relative_view_graph_test` tests exercise the stages with synthetic data,
including outliers and disconnected graphs. Synthetic success is not evidence
of parity with GLOMAP or of quality on real image collections.
`sfm_fixed_rotation_ba_test`, also with `--vulkan`, checks dense and CG BA
with pose priors, fixed rotations and a subsequent free solve.

With `--progress-dir`, accepted positioning states produce camera and coloured
point previews at most once every 1.5 seconds, starting with the first accepted
iterate. Points are limited to 50,000 before building the snapshot; feature
arrays and full tracks are not copied. These early positions are provisional
and can move substantially while the solve converges. Each component replaces
the preview in its own gauge; the largest filtered model is forced to disk
before refinement, and the usual final snapshot replaces it after assembly.
The solver downloads only camera and point coordinates for these previews;
observation scales remain on the device until the final readback.

## Seed-probe removal comparison

On a 2,681-frame 1920x1080 video, with the same saved SIFT features and 49,002
verified pairs, an RTX 5070 and eight host threads:

| Global mapping | Incremental probe | No probe |
|---|---:|---:|
| Wall time | 8m44s | 4m52s |
| Registered cameras | 2,681 | 2,681 |
| Points | 907,212 | 906,005 |
| Mean / median reprojection error | 0.830 / 0.669 px | 0.829 / 0.668 px |
| Peak process RSS | 4.64 GiB | 4.61 GiB |

Both runs used `map --mapper global --threads 8 --no-manage
--no-final-principal-point --no-final-extra-params`; no build ran alongside either.
The second run had warm file and shader caches. The original GUI log independently
recorded 199 seconds finding the probe seed and about one second growing it.
After a similarity alignment, median / 95th-percentile camera rotation differences
were 0.0036 / 0.0185 degrees; median centre displacement was 0.0074% of the capture's
RMS camera radius. These compare two reconstructions, not ground truth, and do not
establish quality across other captures. Refinement still determines peak RAM.
