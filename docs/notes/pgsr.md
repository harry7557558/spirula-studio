# Planar geometry losses

The three PGSR weights default to zero. This example uses the meshing preset
and needs only the training images, cameras and the usual initial splats.

```sh
spirula train meshing --data SCENE --sh-degree 3 --train-batch-size 1 \
    --pgsr-smooth-weight 0.01 --pgsr-geo-weight 0.005 --pgsr-ncc-weight 0.025 \
    --pgsr-warmup 3000 --pgsr-warmup-schedule linear
```

Use 3DGUT or 2DGS with pinhole, fisheye or equisolid training images, with or
without lens distortion. The automatic batch size selects one image. Explicit
larger batches, panoramas, orthographic views, fisheyes split into perspective
faces and cameras whose images are re-distorted onto a fitted lens raise a
configuration error.
Each weight can be used alone. The shared warm-up accepts the geometry
schedules, including `step` for a delayed start. A step with all effective
weights zero skips the extra work.

## Depth and gradients

The existing rasterizer averages ray distances, or log distances with
distortion enabled. With PGSR active it also composites a world-space plane.
For each contributing splat, take the normalized shortest axis (the surfel
normal for 2DGS), orient it toward camera center O and accumulate

```
(n, d) = sum_i T_i alpha_i (n_i, dot(n_i, O - mean_i))
D = d / -dot(n, ray)
```

D multiplies the pixel's ray. Pinhole rays have camera z of one, so D is
optical-axis depth. Fisheye and equisolid rays are unit, so D is distance and
stays defined past 90 degrees off axis. A constant plane yields the same depth
regardless of opacity. The raster adjoint adds gradients to the mean and
inverse shape matrix and propagates the plane's weight through the usual alpha
and transmittance recursion. The discrete axis, facing sign, visibility and
validity decisions are held fixed.

The old depth and normal losses still read their original outputs. The
meshing preset supplies flattening and normal consistency. Mesh extraction
uses its ordinary checkpoint inputs.

## Lenses

The plane is in world space, so the rasterizer's part is the same for every
lens. The losses need undistorted rays, about 50 per pixel for the patch
term. An undistorted lens inverts in closed form and recomputes
it. The OPENCV and THIN_PRISM tiers need an iterative solve, so the reference
view's preparation pass solves each pixel once and stores two floats:

- pinhole: `(x/z, y/z)`, which decodes for free;
- fisheye and equisolid: equal-area azimuthal coordinates,
  `2 sin(theta/2)` along the image direction, which cover the whole sphere and
  decode with one square root and no trigonometry.

The neighbor needs no stored rays. Points are projected into it, and back into
the reference, through the forward model and its adjoint. Projections outside
the range where the distortion is monotonic are rejected, so a folded
polynomial cannot match. One launch handles both views, so a neighbor must
share the reference's camera model and distortion tier. Its coefficients may
differ.

## View selection and losses

DataManager ranks eligible training views with the same kind of lens by
squared baseline divided by the cosine between viewing directions. It excludes
the reference, validation indices, coincident centers and angles over 30
degrees. A separate seed
derived from the sampling seed and step chooses one of the first
`--pgsr-neighbors` (default 4). The comparison uses the neighbor's loaded
resolution, including during progressive training. If none qualifies, only
the single-view term runs.

The neighbor renders first and supplies a fixed depth and luma image. The
reference reuses the same screen and intersection storage. Valid pixels have
at least 0.5 rendered alpha, a foreground mask when present and a positive,
finite, nongrazing intersection. Bilinear samples require four valid taps.

- Smoothness measures local plane consistency: each pixel's plane predicts
  its four neighbors' depths and penalizes `2 * |pred - D_q| / (pred + D_q)`
  weighted by `0.25 * exp(-10 |luma difference|)`. It is exact zero on any
  slanted plane, scale-invariant, and holds neighbor depths fixed.
- Geometry unprojects the reference point, samples neighbor depth at its
  projection and projects the resulting point back. The distance in pixels
  gates both multi-view losses at `--pgsr-reprojection-threshold` (default 1).
  The gradient includes the spatial derivative of sampled neighbor depth.
- NCC intersects each ray in a 5×5 patch with the center plane, then projects
  it into the neighbor. For undistorted pinhole views this equals a plane homography. A patch must fit both views and have variance above
  0.00001 in both. The loss is one minus grayscale normalized correlation.

The [PGSR paper](https://arxiv.org/html/2406.06521v1) uses 11×11 homography
patches and averages over accepted pixels. Here the denominator is the full
reference pixel count, so sparse matches contribute less. The local plane
term supplements the existing normal losses. Luma comes from GT before
appearance correction or calibration warp. Positive affine brightness and
contrast changes cancel in NCC. PPISP, bilateral grids and exposure updates
remain in the RGB path. Note that when `use_calib_warp` is active, RGB fits
warped GT while PGSR still uses unwarped poses and GT luma.

## Memory and checks

The reference plane buffer is overwritten in place with its adjoint gradient,
costing 16 bytes per pixel. Each depth/luma image costs 8 bytes per pixel. With
equal sizes the total is 24 bytes per pixel for smoothness or 32 with a
neighbor, plus three scalar loss totals. A distorted lens adds 8 for its rays. An image-side color conversion
requires a temporary copy of the raw input. The host holds one additional
decoded batch and caches the top-`k` neighbor IDs per reference view. Disk
mode decodes that neighbor on demand without disturbing the eval/val prefetch
slot. Neighbor rendering forces `sh_degree = 0` and clears `tile_active`.

`planar_grad_test` checks the losses and raster adjoints against finite
differences for each lens, and that two views of a textured plane agree at the
true geometry but not with a wrong coefficient. `data_manager_validation_test` checks selection in both cache
modes. The CLI reports weighted terms as `pgsr_smooth`, `pgsr_geo` and
`pgsr_ncc`.
