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
otherwise it is the online softmax. It writes the colour and the per-pixel
log-sum-exp.

The backward stages the tile's pixels with a nonzero gradient (direction,
-lse, dL/drgb and its dot with the pre-clamp colour) in shared memory, then
turns the loop around: a batch of n cells (a power of two from 8 up) gives
each cell 256/n adjacent lanes that split the pixels, sum by shuffles, and
add the cell's seven gradients with one atomic each. Per pixel and cell that
is w = exp(logit - lse), sum w*g, and with dL/dlogit = w*(g.c_k - g.rgb) the
sums of it and of it times d; a cell's site, log sharpness and colour
gradients follow from those three (`sv_site_grad`).

## Speed

RTX 5070, one image, every pixel with a gradient (`background_sv_parity
bench`). "seed" is the uniform sharpness a run starts from; "spread" varies
log tau by +-0.5.

| resolution | skybox | CUDA fwd / bwd ms | Vulkan fwd / bwd ms |
|---|---|---|---|
| 1920x1080 | SH degree 4 | 0.10 / 1.64 | 0.09 / 4.49 |
| 1920x1080 | `sv` 256 cells, seed | 0.12 / 0.36 | 0.16 / 0.36 |
| 1920x1080 | `sv_1` 256 cells, seed | 0.12 / 0.42 | 0.16 / 0.38 |
| 1920x1080 | `sv` 1024 cells, spread | 0.06 / 0.15 | 0.08 / 0.16 |
| 1920x1080 | `sv_1` 1024 cells, spread | 0.16 / 0.41 | 0.20 / 0.45 |
| 3840x2160 | SH degree 4 | 0.37 / 6.73 | 0.38 / 17.4 |
| 3840x2160 | `sv_1` 1024 cells, seed | 0.56 / 1.58 | 0.72 / 1.81 |

At the seed the two versions cost the same. Spread sharpness prunes `sv`
(cells less sharp than their neighbours drop out of reach) but not `sv_1`,
whose softer cells reach further.

About 0.1 ms of the 1080p backward is reading 28 bytes a pixel. 64 cells cost
as much as 256 at the seed (tau = 8 keeps every cell in reach of every
pixel). Past ~1024 cells the per-tile pass over every cell's bounds starts
to show.

Bicycle at images_4 (1237x822), 7k steps on Vulkan: the SH degree-4 backward
took 2.13 ms a step, the most of any kernel in it; SV with 1024 cells took
0.09 ms forward and 0.19 ms backward. Eval PSNR was 23.63 (`sh`), 23.71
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
uniform and spread sharpness); `dump` on CUDA and `compare` on Vulkan cover
every camera model and distortion tier. `engine/background_checkpoint`
covers save, resume, export and scene slots.
