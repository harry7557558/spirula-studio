# Spherical Voronoi skybox

`background_mode skybox` learns a sky as a function of the world ray
direction. `background_skybox_format` picks how: `sh` is the degree-N
spherical harmonics it always had, `sv` a soft spherical Voronoi partition
(Di Sario et al., *Spherical Voronoi: Directional Appearance as a
Differentiable Partition of the Sphere*, CVPR 2026) as the paper weights
it, and `sv_1` the same partition with each cell's logit shifted (below). Both feed the same
image into the appearance chain, so everything downstream of the skybox
image (the blend, the transparency draws, PPISP, the viewer) is shared.

## The function

Over K cells (`background_sv_cells`):

    rgb(d) = max(sum_k w_k(d) c_k + 0.5, 0)
    w_k(d) = softmax_k(tau_k * (s_k . d - shift)),  s_k = raw_k / |raw_k|,  tau_k = exp(log_tau_k)

with shift 0 for `sv` and 1 for `sv_1`.

The paper's text has tau_k = |s_k|; its released code a separate learned log
sharpness per site, which is what this follows. The +0.5 and clamp match the
SH skybox, so zero colours start the same mid-grey.

The shift is ours. With equal sharpness it is the same constant in every
logit, so `sv_1` is the paper's softmax. In `sv`, a cell's logit at its own site is
its tau, and between two cells the boundary sits where
theta_b^2 - theta_a^2 = 2 ln(tau_a / tau_b), whatever tau is: a cell 10%
sharper than its neighbour outscores it everywhere within 26 degrees. That is
harmless at the paper's 8 cells per splat, but with hundreds of cells
training makes a few slightly sharper cells swallow their neighbours: at 1024
cells on bicycle, log tau spread by only 0.06 (std) in 7k steps and the
skybox showed about 30 regions. In `sv_1` every cell scores 0 at its own
site and sharpness only sets how fast it falls off, so the boundary moves by
the square root of the tau ratio instead. Both share the parameters, seed,
rates and kernels; the version is a shift the kernels take, and checkpoints
record it as state.json's background mode.

Parameters are one float array, sites [K,3] | log_tau [K] | colors [K,3]
(`core/SphericalVoronoi.h`), stored as `eng.bg_sky.sv_params` in
checkpoints with its Adam moments `sv_g1`/`sv_g2`.

The seed puts the sites on a Fibonacci sphere with tau = K/8: neighbours at
the mean spacing (4 pi / K) differ by pi/4 in logit, the same blend the
paper's tau = 1 gives its 8 cells per splat. log tau is clamped at 12
(tau = 1.6e5); the clamped side gets no gradient. Logits are computed in
float from tau * s_hat, so they carry ~1e-7 tau of rounding (1e-4 at tau =
1000), which bounds how closely any two implementations agree.

The colours can start from the photos (`background_from_photos`). Unset, that
happens only when the dataset has three-class masks (`mask_mode
segment_and_ignore`), which say what is sky; off, or when no photo can be read,
they start grey. `data/SkyPrior.cpp` stacks
training photos by direction, never the held-out ones, takes a weighted median,
and averages that over 8 degrees. It reads only enough photos to give each
direction 64 views where it has that many, spread over the camera positions.
Where little of the 8-degree window has direct support, the map fades to its
average colour. Each cell takes the map's colour at its site, and the run folder
keeps the map as `sky_prior.png`, laid out as `background.webp`
(`background_export_y_up`). The app counts the photos as they are read and can
skip the rest, which starts the cells grey. A cell whose colour already fits leaves
splats nothing to gain from standing in for the sky, or for a plain wall. The
map is smooth because parallax puts any sharp edge in the wrong place for
most views. Pixels a mask file ignores stay out of it. A resumed run keeps the
checkpoint's sky and builds no map.

The map is also kept in the dataset, as `.spirula-sky/<key>.png` with its
figures in a `.json` beside it (`data/SkyCache.cpp`), and a run that would build
the same one reads it instead, without decoding a photo or loading a model. The
key covers the training photos (path in the dataset, size and time), their
cameras, their masks by content and how the settings read them, the masking
model's file, and the settings of the map. It does not cover the code: raise
`kRevision` there when `skyprior::build` changes its result. The 16 used last
are kept; the folder can be deleted at any time. A skipped map, or one whose
masking model failed, is not kept.

Sky comes first (`background_find_sky`, on by default). Left to a vote, roofs,
trees and rooms outnumber the sky in most directions of a capture that frames a
building. So sky pixels are told apart: background marked in the dataset's
masks, or else what a masking model already installed finds as "sky"
(`spirula-masks-small` first, then SAM 3;
`app/SkyFinder.cpp`; nothing is downloaded, and without one the map is as
above). `data/SkyFirst.cpp` then does three things:

- It searches at most 350 photos, skipping those that stay under 10 degrees
  above the horizon and stopping after 100 without any sky. Half of each batch
  is random, half is near cameras whose photos showed sky. On two captures (705
  and 1249 photos, the second mostly indoors) this found 98% and 94% of the sky
  that searching every photo did, against 98% and 69% for a random pick
  (with SAM 3).
- A direction at least two photos saw as sky takes only those views, and
  everything above the lowest sky on a bearing counts as sky.
- Sky no photo reaches is predicted by a fit of degree 2 to what was seen, held
  to its 10th to 90th percentile colours. With the sky above 45 degrees hidden,
  the error was 18 of 255 on a blue sky and 7 on an overcast one, against 41 and
  11 for the average colour.

The sky's lower edge then comes down by half its height above the horizon
(`Params::lower`). Buildings and trees are smeared into the map above their
true tops, since near cameras see them higher than far ones, and where splats
are thin training paints that ghost back in. The edge is the lowest sky per
degree of bearing, smoothed (a 15 degree median, then a Gaussian of 8); sky and
the rest are averaged apart and meet over 3 degrees. In a street between tall
buildings (2093 photos, 7k steps) this cut the splats in open sky from 357 to
191 and the area they cover from 1.25 to 0.40 steradians. Around a wide fountain
square it changed little, distant roofs included.

Each parameter group has its own Adam rate: `background_sv_color_lr`,
`background_sv_site_lr`, `background_sv_sharpness_lr` (defaults 1e-3, 2e-3,
6e-3, constant; the paper's are 8e-4 / 2e-3 / 6e-3 with a cosine decay of
the last two).

## Kernels

`kernels/background/BackgroundSphericalVoronoi.cu` and
`backend/vulkan/shaders/background_sv.slang` share the math in
`shaders/spherical_voronoi.slang` and the constants in
`shaders/spherical_voronoi.h`.

A dense evaluation costs K exponentials per pixel. Instead a block owns a
tile of pixels and keeps only the cells that can matter anywhere in it:

1. The tile's rays fit in a cone (axis = their normalized mean, half-angle =
   the widest of them), so each cell's logit over the tile is bounded by
   `sv_logit_bounds` without touching pixels.
2. The best lower bound is a floor on every pixel's maximum logit. A cell
   whose upper bound is more than 14 below it weighs under e^-14 = 8e-7 of the
   largest term at every pixel; the cells past it add up to ~3e-6, under the
   float rounding of logits as large as tau. The backward uses each pixel's
   stored log-sum-exp instead of the floor.
3. Kept cells are compacted in index order into a ring and processed in
   batches, so the sum order is fixed and the result deterministic up to the
   backward's atomics.

At the seed a pixel sees about 72 cells for K >= 256 (the cull radius
shrinks as tau = K/8 grows), and all of them for K <= 64. How that changes
as training spreads the sharpness depends on the version (see Speed).

The forward runs four pixels a thread. When the tile's logits span at most
64 (`sv_fixed_reference`), one reference, the best upper bound, stands in
for every pixel's maximum, so the softmax is a branch-free `exp2` sum;
otherwise it is the online softmax. It writes the colour and, when the
backward will read it, the per-pixel log-sum-exp.

The backward stages the tile's pixels with a nonzero gradient (direction,
-lse, dL/drgb and its dot with the pre-clamp colour) in shared memory, then
turns the loop around: a batch of n cells (a power of two from 8 up) gives
each cell 256/n adjacent lanes that split the pixels, sum by shuffles, and
add the cell's seven gradients with one atomic each. Per pixel and cell that
is w = exp(logit - lse), sum w*g, and with dL/dlogit = w*(g.c_k - g.rgb) the
sums of it and of it times d; a cell's site, log sharpness and colour
gradients follow from those three (`sv_site_grad`).

Vulkan caps a grid axis at 65535 workgroups, so both kernels fold the tiles
into two axes and take the batch on the third. Unfolded, the backward's
32x16 tiles passed the cap at 33 MP and a 60 MP image could not train.

## Memory

A skybox keeps no full-resolution buffer of its own, in either format.

- The forward renders it into a slice of the alias arena's tile-intersect
  phase: the appearance chain reads it there, and the loss phase reuses
  the bytes.
- The backward renders it again into the image-backward phase, which the
  bilateral grid's replay of the chain also uses; SV adds its log-sum-exp.
  Same kernel, same inputs, so the same bits: the chain and the skybox
  backward read what they did when the forward's image was kept.
- Its image gradient is not stored. The chain's backward leaves
  dL/d(pre-blend render) in `v_render`, and the blend makes the skybox's
  `T * v_render` outside the randomized draw, which the skybox backward reads
  in place (`kernels/background/SkyboxImageGrad.h`).
- A draw with no mask to keep it out (the `hdr` preset's, with no masks)
  covers every pixel: the skybox shows nowhere and its gradient is zero, so
  it is not rendered at all.

Before, the image (12 bytes a pixel), the gradient (12) and SV's
log-sum-exp (4) were pool slots of their own: 1.6 GiB at 60 MP. At high
resolution the loss phase sizes the arena and both phases stay well under
it, so the slices are free. On the 60 MP set of
[vram-high-res.md](vram-high-res.md) (`hdr` without its draw, so the skybox
shows; no normal maps) the arena stayed at 2484 MiB, and the tile and
image-backward phases rose from 345 MiB to 1034 MiB (`sh`) and 1263 MiB
(`sv_1`, 256 cells). Pool + scratch, and the time of 30 steps (CUDA, mean of
two) or the GPU time of 20 (Vulkan; 40 at 15 MP):

| | before | after |
|---|---|---|
| 60 MP `sh`, CUDA | 7230 MiB, 26.0 s | 5849 MiB, 23.7 s |
| 60 MP `sv_1`, CUDA | 7486 MiB, 23.8 s | 5874 MiB, 24.2 s |
| 60 MP `sh`, Vulkan | 7227 MiB, 17.0 s | 5859 MiB, 10.1 s |
| 60 MP `sv_1`, Vulkan | could not train | 5844 MiB, 10.6 s |
| 15 MP (`images_2`) `sv_1`, Vulkan | 2243 MiB, 5.61 s | 1839 MiB, 5.62 s |

The price is one more skybox forward a pass: 7.0 ms for `sv_1` at 60 MP with
this set's OpenCV distortion (4.7 with the bench's pinhole rays), 4.1 ms for
`sh`, partly paid back by what the chain's backward no longer writes. `sv_1` ends up 1.5%
slower at 60 MP on CUDA and 0.6% at bicycle's images_4 (3000 steps, 20.4 to
20.5 s); `sh` is 10% faster at both, from its backward (below).

## Speed

RTX 5070, one image, every pixel with a gradient (`background_sv_parity
bench`). "seed" is the uniform sharpness a run starts from; "spread" varies
log tau by +-0.5.

| resolution | skybox | CUDA fwd / bwd ms | Vulkan fwd / bwd ms |
|---|---|---|---|
| 1920x1080 | SH degree 4 | 0.09 / 0.13 | 0.09 / 0.13 |
| 1920x1080 | `sv` 256 cells, seed | 0.12 / 0.33 | 0.16 / 0.34 |
| 1920x1080 | `sv_1` 256 cells, seed | 0.12 / 0.34 | 0.16 / 0.34 |
| 1920x1080 | `sv` 1024 cells, spread | 0.06 / 0.16 | 0.08 / 0.18 |
| 1920x1080 | `sv_1` 1024 cells, spread | 0.15 / 0.44 | 0.19 / 0.41 |
| 3840x2160 | SH degree 4 | 0.39 / 0.42 | 0.36 / 0.44 |
| 3840x2160 | `sv_1` 1024 cells, seed | 0.63 / 1.59 | 0.71 / 1.56 |
| 6336x9504 | SH degree 4 | 2.77 / 2.99 | 2.61 / 3.07 |
| 6336x9504 | `sv_1` 256 cells, seed | 3.60 / 10.1 | 4.73 / 10.7 |

At the seed the two versions cost the same. Spread sharpness prunes `sv`
(cells less sharp than their neighbours drop out of reach) but not `sv_1`,
whose softer cells reach further.

About 0.1 ms of the 1080p SV backward is reading 32 bytes a pixel. 64 cells cost
as much as 256 at the seed (tau = 8 keeps every cell in reach of every
pixel). Past ~1024 cells the per-tile pass over every cell's bounds starts
to show.

The SH backward sums each thread's pixels in registers
(`sh_dir_coeffs_grad_add`) and adds them once per workgroup; it used to add
every pixel's 75 terms through shared-memory block reductions (CUDA) or
per-thread scratch in global memory (Vulkan), 1.64 and 4.49 ms at 1080p, and
188 ms a pass on Vulkan at 60 MP, 40% of the step.

Bicycle at images_4 (1237x822), 7k steps on Vulkan: the old SH degree-4
backward took 2.13 ms a step, the most of any kernel in it; SV with 1024 cells
took 0.09 ms forward and 0.19 ms backward. Eval PSNR was 23.63 (`sh`), 23.71
(`sv`) and 23.66 (`sv_1`), within run noise -- bicycle's sky
is a small share of its pixels -- but only `sv_1`'s skybox showed detail at
the cell scale.

What did not pay: two cells per thread in the backward (no gain, more
registers), and a batch layout that kept every warp load to four pixels with
a second, shared-memory reduction (77 registers, slower). A serial sum of
the lane groups through shared memory cost 0.05-0.08 ms at 1080p, which the
shuffles removed.

## Checkpoints and the viewer

`checkpoint/BackgroundExport.h`'s `Skybox` loads either format, and
`background.webp` renders either (`sv_host_eval_tile` culls per 16x16 tile
as the kernels do). A resume takes the format and cell count from the
checkpoint, whatever the config says, and drops the other format's buffers
so the next save holds one skybox. The GUI viewer's scene slots take an SV
skybox through `engine_scene_set_background_sv`.

## Checking it

`background_sv_parity check` compares both backends with a dense
double-precision reference over pinhole and fisheye rays (1 to 4096 cells,
uniform and spread sharpness), the gradient rebuilt from a random
transmittance and a draw mask, and an image tall enough to fold the grid;
`dump` on CUDA and `compare` on Vulkan cover every camera model and
distortion tier. `appearance_parity` holds `T * v_render` to the per-stage
blend's skybox gradient. `engine/background_checkpoint` covers save, resume,
export and scene slots. The arena lifetimes are what `SS_POOL_ALIAS_POISON=1`
training runs check (docs/notes/vram-splat-x-pixel.md).
