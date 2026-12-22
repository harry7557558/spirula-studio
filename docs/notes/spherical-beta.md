# Spherical-beta lobes

Spherical beta (SB) is the view-dependent colour of Deformable Beta Splatting
(Liu et al., SIGGRAPH 2025): a few explicit specular lobes per splat in place
of, or on top of, the SH bands. The Gaussian kernel and the 3dgs / mip / 3dgut
primitives are unchanged; only the colour a splat shows the camera is. Both
backends render and train them.

## The model

A lobe is six raw numbers, `(r, g, b, theta, phi, beta)`. With `d` the unit
direction from the camera to the splat (the one SH is evaluated in),

    axis   = (sin theta cos phi, sin theta sin phi, cos theta)
    colour = max(SH(d) + 0.5, 0) + sum over lobes of
             softplus(rgb) * max(dot(d, axis), 0) ^ (4 exp(beta))

`softplus` has sharpness 10 ln 2, so `softplus(0) = 0.1`. The lobes sit
outside the SH clamp, and their amplitude is non-negative, so they only ever
add light. This is the formulation of the reference code, gsplat's port and
PlayCanvas's renderer, and our files open in the latter two.

`--sb-lobes N` (1..8) turns them on; unless `--sh-degree` is also given it
drops to 0, so the lobes replace the bands -- the published setting is SH 0
with 2 lobes. Both together are allowed: the row then holds both. On
`--resume` the checkpoint's degree stays, so `--sb-lobes` adds lobes to a
trained model rather than discarding its bands.

## Where the lobes live

One splat's view-dependent colour is one row of `features_sh`: the SH bands
past the DC, then the lobes, two float3 each -- `(r, g, b)` and
`(theta, phi, beta)` (`core/ColorBasis.h`). Keeping them in the SH row rather
than a seventh attribute is what makes every path that only moves rows work
unchanged: densify's copies and relocations, the q8/q16 value codec in both
of its layouts, the 8-bit Adam state, the grad-quant accumulator, checkpoint
save / resume, scene slots. The cost is that a row's width no longer says the
SH degree, so the split travels with the row as a `ColorBasis`.

What does know the split:

| what | where |
|---|---|
| colour and its VJP | `src/shaders/spherical_beta.slang` (one lobe); the row, fp32 or codec, in `backend/vulkan/shaders/view_color.slang` (Vulkan) and `row_to_color_*` in `src/shaders/harmonics.slang` (CUDA), shared by projection fwd / bwd / grad-quant / FPBO |
| per-cell optimizers | `SbOptimCells` (`sb_cells.slang` on Vulkan): own rate, own regularizer (`--sb-reg`), no colour trust region; FPBO the same per splat |
| the file | `checkpoint/SplatPly.{h,cpp}`, `EngineCheckpoint.cpp` |
| a placement baked on save | `checkpoint/SplatTransform.cpp`: the axis turns with the model |
| seeding, resume, merge | `TrainerCore.cpp`, `checkpoint/Adapt.cpp`, `checkpoint/SplatMerge.cpp` |
| the standalone viewer | `viewer/src/viewer.cpp` activates lobes at load, `viewer/js/shaders.js` adds them |

A viewer's **SB** slider draws only a row's first lobes. The row keeps its
layout: `ColorBasis::sb_active` (`forward_3dgs`'s `sb_lobes`) caps what a launch
evaluates, and in GLSL `uSbLobes` counts the lobes drawn while `uSbStored` is the
stride. On Vulkan each count is a pipeline of its own, compiled the first time it
is drawn.

## On CUDA

Vulkan folds the lobe count into a specialization constant, as it does the
SH degree. CUDA instantiates its kernels per SH degree, and a lobe-count axis
on top would multiply FPBO's 1200 instantiations. Instead each primitive gets
one more, `PrimT<kDynamicColor>` (`core/ColorBasis.h`), whose world buffer and
splats carry a `ColorSpec` -- the active bands, the lobes and where they start
-- and evaluate the row at that basis (`row_to_color_*`). Every row with lobes
takes it, whatever the degree; SH-only rows keep their kernel per degree, so
they compile and run as before. `primitives/ColorDispatch.cuh` makes that
choice for every launcher. In the dynamic kernels the register gradient row
is the widest a row can be (`ColorBasis::kMaxCoeffs`), indexed as
`features_sh` is.

What that costs, `fpbo_bench 2000000 40 <sh> <lobes>` on an RTX 5070
(quantization level 1, ms per call):

| | FPBO | qgrad | adam |
|---|---|---|---|
| SH 3 (kernel per degree) | 3.79 | 5.13 | 3.89 |
| SH 0 + 2 lobes | 3.26 | 2.05 | 1.05 |
| SH 0 + 4 lobes | 4.71 | 2.54 | 2.13 |
| SH 3 + 2 lobes | 10.09 | 6.34 | 5.09 |

The run-time degree puts the SH registers in local memory, which is what
SH 3 + 2 lobes pays for; the published SH 0 + 2 lobes costs less than SH 3.
SH-only rows run as before. bonsai at 30k steps with 2 lobes, the recipe
below on one machine the same day: CUDA 30.02 / 31.31 / 0.932 (psnr /
cc_psnr / ssim), Vulkan 30.06 / 31.38 / 0.932.

## Training

A fresh lobe starts at amplitude 0 (0.1 after the softplus) and sharpness 0
(exponent 4), as the reference trainers seed it, but with its axis uniform on
the sphere (`theta = acos(1 - 2u)`) where they draw theta uniformly, which
crowds the poles. All six numbers share one Adam rate, `--features-sb-lr`.
`--sh-reg` does not reach the lobes; they have their own penalty, below.

Every gradient flows: amplitude, axis, sharpness, and through the view
direction to the mean, as the SH bands' does. The weight's slope `n d^(n-1)`
is unbounded at the hemisphere's edge when `n < 1` (beta < -ln 4), and the
reference trainer takes it as it is; it only feeds the lobe's own Adam
there. Here it also reaches the mean, and in the split path an 8-bit
gradient block whose bound one spike sets, so for `n < 1` the backward
evaluates the slope no nearer the edge than `d = 1e-3` -- inside that, an
fp32 dot of unit vectors is mostly rounding -- which caps it near 53 times
the amplitude. The forward is exact, and so is the gradient for `n >= 1`,
which is continuous at the edge.

### `--sb-reg`

Left alone, broad bright lobes cancel a base colour that has drifted, but
only along the directions training looked from. From elsewhere -- a camera
near the ceiling of a room shot at chest height -- the cancellation fails and
plain surfaces show coloured patches.

`--sh-reg` is `sum c^2` over the bands above 0: by Parseval, the energy of
the view-dependent colour over the sphere. That measure suits lobes badly,
since a lobe `a max(cos t, 0)^n` has energy `2 pi a^2 / (2n + 1)`, and it can
pay less by turning sharper. The energy of its *gradient* over the sphere is

    integral |grad f|^2 = 4 pi n^2 a^2 / (4 n^2 - 1)  ->  pi a^2

within 2% of the limit from the initial exponent of 4 up: it does not depend
on where the lobe points or how sharp it is (the Dirichlet integral is
conformally invariant in 2D, and a sharp lobe sees a flat sphere). It is also
what randomly turning the view direction would cost: turning by a small angle
`e` changes the colour by `e^2 / 2` times that integral, summed over
directions. So the axis and sharpness take no gradient from it; only the
amplitude does.

What is left to choose is how to measure a colour. A highlight has roughly
the colour of the light, so its amplitude is close to grey, while a lobe that
patches up a drifted base colour is tinted. With `m` the mean of a lobe's
three activated amplitudes `a_c`, the penalty weighs the two apart:

    sb_reg / (3N) * sum over lobes of  sum_c (a_c - m)^2  +  3 m^2 / 30

normalized as `--sh-reg` is, the `pi` folded into the weight. The small grey
share (`kSbRegGrey`) puts out lobes no camera sees, which otherwise keep the
0.1 they start with. A penalty with equal shares has to be strong enough to
dull real highlights before the tint goes (Results).

FPBO holds a lobe's three amplitudes together. The per-cell optimizers read
the two siblings of the cell they step, which may have taken this step
already; that is one learning-rate step off, in a term that moves slowly.
Adding it to the gradient in the projection backward instead would lose it:
the accumulator there is 8-bit against its block's largest gradient.

The lobes take no trust region. The colour one (3DGS^2-TR, on for linear
colour) bounds a band's step by how far it moves the splat's colour. Carried
to a lobe through its slopes in the worst view direction, it cost bonsai
0.08 dB and left the hdr preset on a private dataset within run-to-run spread
(below), so it was dropped.

## Quantized training

At the default `--quantization-level 1` the lobes ride the row's codecs as
they are: 16-bit values with one bound per 256 splats, and the 8-bit joint
`(u, log s)` Adam state. Nothing there is lobe-specific, and nothing needed
to be -- with one exception that was a bug for SH as well.

Densification copies a row into its destination's block, and that copy used
to clip to the block's current bound. A block an add is still filling has the
bound `(0, 0)`, so an added splat came out with every cell 0. For SH that
only drops the source's view dependence. For a lobe, zero is a lit lobe
(`softplus(0) = 0.1`, exponent 4) facing +z, every lobe of the splat the
same one, and the axis starts at the pole, where `phi` has no gradient. On
bonsai, 63% of the lobe axes ended within 37 degrees of +z (`cos theta >
0.8`) against 13% at level 0. The copy now records how far the destination
bound must widen, re-encodes the blocks that widen, then copies
(`kernels/densify/DensifyQuantCopy.cuh`, `densify.slang`); `densify_parity`
checks that every copied row decodes to its source's.

## Rotation

Turning a model by `R` turns each lobe's axis to `R axis`, written back as
angles (`sb::rotate_lobe`); amplitude and sharpness do not change. theta comes
back in `[0, pi]` and phi in `(-pi, pi]` -- the same axis, which is all the
colour depends on. `splat_transform_render` renders a model, bakes a
similarity into it, moves the camera by the same similarity and requires the
same image (mean |d| ~3e-7), and a control with unturned lobes must differ.

## The file

After `f_rest_*`, `sb_params_{f * L + l}` holds field `f` of lobe `l` --
field-major, as Deformable Beta Splatting's code and gsplat write it. A file
without them is an ordinary 3DGS PLY, and a viewer that does not know them
shows the base colour. The reference code's own reader also wants SH named
`sh0_*` / `shN_*` and a `beta` kernel property, so it does not open these;
gsplat and PlayCanvas do. `spherical_beta_test` pins the layout against a
file written by hand.

## Tests

- `sb_parity` (both backends): the projection forward against a
  double-precision host model in fp32 and through both codec layouts at 8 and
  16 bits; the projection backward against central differences (lobes, mean,
  DC); the grad-quant accumulator within half a quantum of the plain backward;
  FPBO's in-kernel gradient against the plain one.
- `fpbo_split_parity` runs again with lobes: one step of FPBO and of the
  split-batch optimizers must agree at both quantization levels.
- The dump-compare tools hold the two backends together on rows with lobes:
  `projection_parity` (plain, packed, both codecs, 2DGS), `proj_bwd_parity`,
  `projqgrad_parity`, `fpbo_parity` (both levels, the SH warmup's zero cells
  between the bands and the lobes), `optim_parity` and `optimgeo_parity`
  (the per-cell optimizers). Their rows come from `backend/tests/LobeRows.h`.
- `splat_transform_render`, `spherical_beta_test`: above.

## Results

mip-NeRF 360 at 30k steps, the default `3dgs` preset (1M splats), quantization
level 1, FPBO; `images_2` (`images_4` for garden), every 8th view held out.
`cc_psnr` is after a per-image colour correction. One run each, RTX 5070.

| scene | SH 3: psnr / cc_psnr / ssim | 2 lobes: psnr / cc_psnr / ssim |
|---|---|---|
| bonsai | 31.31 / 33.03 / 0.949 | 31.57 / 33.29 / 0.949 |
| counter | 28.70 / 29.62 / 0.917 | 29.55 / 30.15 / 0.920 |
| garden | 26.68 / 27.45 / 0.854 | 27.07 / 27.46 / 0.852 |
| room | 31.35 / 32.31 / 0.929 | 31.36 / 32.35 / 0.929 |

Two lobes match or beat SH 3 in psnr on all four, and ssim is within
0.002. With `--sh-reg` also applied to the lobes, as an earlier build did,
2 lobes scored 31.48 / 29.44 / 27.01 / 31.42 psnr. On bonsai (the last two
rows are from that build):

| bonsai | psnr | cc_psnr |
|---|---|---|
| SH 3 | 31.31 | 33.03 |
| 2 lobes | 31.57 | 33.29 |
| 4 lobes | 31.67 | 33.29 |
| SH 3 + 2 lobes | 31.95 | 33.59 |
| 2 lobes, split path | 31.51 | 33.26 |
| SH 3, split path | 31.19 | 33.02 |
| 2 lobes, level 0 | 31.54 | 33.27 |
| SH 3, level 0 | 31.20 | 32.95 |
| 2 lobes, `--features-sb-lr 0.005` | 31.50 | 33.12 |
| 2 lobes, lobe trust region | 31.40 | 33.09 |

Private dataset (hdr preset, 10k steps, 2 lobes, two runs each): cc_psnr
31.759 / 31.748 without the lobe trust region, 31.741 / 31.778 with it.

Cost on bonsai, summed GPU time over the run (`SS_PROFILE=1`) and the splat
buffers' high-water at 1M splats:

| bonsai | FPBO | all kernels | splat VRAM |
|---|---|---|---|
| SH 3 | 201 s | 539 s | 351 MiB |
| 2 lobes | 59 s | 388 s | 222 MiB |
| 4 lobes | 82 s | 410 s | 267 MiB |
| SH 3 + 2 lobes | 259 s | 597 s | 397 MiB |

In the split path the projection backward and optimizers take 77 s with
2 lobes against 218 s for SH 3. `fpbo_bench 2000000 40 <sh> <lobes>` times
the kernel alone: 20.7 ms (SH 3), 5.9 ms (2 lobes), 8.3 ms (4 lobes). An
SH-only model costs what it did before lobes existed (21.0 ms here against
21.4 ms on master).

### `--sb-reg`

Every 8th view held out, 30k steps, 1M splats; LPIPS-A / psnr after the
aligned colour fit. Garden, bonsai and kitchen without the penalty, and garden
and kitchen with it, are means of two runs; two runs differ by up to 0.0008 /
0.13 dB. SH 3 is one run each.

| scene | SH 3 | 2 lobes, no penalty | 2 lobes, `--sb-reg 0.1` (default) |
|---|---|---|---|
| bicycle | 0.1634 / 27.20 | 0.1697 / 27.09 | 0.1690 / 27.14 |
| garden | 0.0947 / 29.12 | 0.0990 / 29.13 | 0.0995 / 29.13 |
| bonsai | 0.1105 / 33.55 | 0.1100 / 33.84 | 0.1100 / 33.78 |
| kitchen | 0.0860 / 32.77 | 0.0855 / 32.87 | 0.0862 / 32.79 |
| train | 0.0899 / 27.37 | 0.0941 / 27.21 | 0.0942 / 27.19 |
| sedan | 0.1343 / 27.19 | 0.1344 / 27.09 | 0.1340 / 27.11 |

The default costs nothing beyond that spread. SH 3 stays 3-5% ahead in LPIPS-A
on bicycle, garden and train, with or without the penalty. Mild floater
suppression's 0.3 takes bonsai to 0.1110 / 33.65 and leaves train at 0.0936 /
27.19. On bonsai the split path scores 0.1101 / 33.85 and CUDA 33.85 dB.

What it is for does not show in held-out views, which sit among the training
ones. A private room shot from standing height with mild floater suppression
has a plain tiled floor. Averaging the floor splats' view-dependent colour
over 8 cm cells and 48 eyes near the ceiling, its rms deviation from the
surrounding 0.5 m, in percent of full scale, split into tint and brightness:

| room | tint | brightness |
|---|---|---|
| 1M splats, 10k steps: SH 3 (2 runs) | 1.64 | 1.84 |
| 2 lobes, no penalty (4 runs) | 3.30 | 5.80 |
| 2 lobes, 0.3 (3 runs) | 1.18 | 3.96 |
| 3M splats, 30k steps: SH 3 | 1.93 | 1.53 |
| 2 lobes, no penalty | 3.20 | 14.85 |
| 2 lobes, 0.3 | 0.72 | 2.19 |

What else was tried, on the small room runs (tint) and bonsai:

| penalty | room tint | bonsai |
|---|---|---|
| equal shares of tint and grey, 0.02 | 2.45 | 0.1105 / 33.71 |
| equal shares, 0.1 | 1.78 | 0.1123 / 33.31 |
| tint only, 0.3 | 1.01 | 0.1113 / 33.70 |
| tint plus 1/30 grey, 0.3 | 1.18 | 0.1110 / 33.65 |
| tint 1, grey 0.01 | 0.38 | 0.1113 / 33.62 |

Without the grey share, train falls to 0.1000 / 26.88. The plain energy
`a^2 / (2n + 1)` let the lobes escape as expected: the median exponent went
from 4 to 5.4-6.1 and the 90th percentile from 6 to 11-12.5. Turning each
splat's view direction at random by 5 degrees instead of penalizing left the
tint at 3.10; by the identity above that is the same kind of penalty, only a
weak one.

Cost, resuming one bonsai checkpoint at 12k steps for 1500 more, at 1M splats
on Vulkan: FPBO 2.18 ms a step against 2.19 without the penalty, the whole step
14.9 ms and 329 MiB either way. In the split path the row's optimizer goes from
0.55 to 0.62 ms, for the siblings it reads. CUDA was not timed against a build
without the penalty.
