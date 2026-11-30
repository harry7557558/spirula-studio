# Relocating low-impact splats

`--relocate-low-impact-fraction 0.02` (off by default) changes what MCMC
relocation counts as dead. By default a splat is dead when it is nearly
transparent or never weighs much in any pixel. With this option each refine
also retires the given share of the splats whose removal would change the
training renders least, and relocation moves them where the densify score asks
for detail, like any other dead splat.

The two tests overlap less than one might expect. A splat can be fully opaque
and still change nothing: it sits behind another one of the same colour, or
duplicates a neighbour. Opacity and peak weight cannot see that; the change
in the render can.

## The score

For a pixel blended front to back, splat i contributes `alpha_i T_i c_i`.
Removing it lets everything behind it show through `1 / (1 - alpha_i)` more,
so the pixel changes by

    delta_i = alpha_i / (1 - alpha_i) * (T_i c_i - R_i)

where `R_i` is what splat i and the splats after it add to the pixel. The last
splat the forward blended reveals nothing behind it, so its change is just
`alpha_i T_i c_i`. Two passes over a pixel's list give every `delta_i`: the
first sums the colour, the second peels it splat by splat.

`SplatImpact.cu` (and `splat_impact.slang` on Vulkan) accumulates
`|delta_i|^2` per splat after each scored forward. It samples one pixel of
every 4x4 block per step and moves that pixel by 7 each call, so 16 steps
cover every pixel. Each sampled splat gets at least `1e-30`, which tells a
splat that changes nothing apart from one no sample reached. Only the first
kind is retired.

At the refine the lowest `fraction * N` sampled scores go: their opacity drops
to a logit of -30 and, when the max-weight test is on, their peak weight to 0,
so either dead test catches them. Then the scores reset for the next window.
The pass reads the 2D screen rows, so it runs for `3dgs` and `mip` only.

## Scoring window

`--low-impact-score-steps` (default 20) scores only the last steps before each
refine instead of the whole window. That is cheaper, and it measured clearly
better (below). Why is not established. A plausible reading is that a splat
useless 80 steps ago may have found its place since, and a score summed over
the whole window still remembers it.

## Measurements

Two masked object captures, production settings (`--primitive mip`,
`--cap-max 300000`, `--steps-scaler 0.3`, 9000 steps), held-out views every
8th image, alcc PSNR. Base is the mean of three seeds (spread about 0.5 dB);
the others are the mean of two.

| | capture A | capture B |
|---|---|---|
| base | 18.7 | 17.7 |
| 2%, whole window scored | 18.7 | 17.9 |
| 2%, last 20 steps scored | 24.8 | 20.9 |

With fewer extra options, one seed of capture A went from 19.5 to 25.3.

Training-view PSNR drops by 1 to 2 dB at the same time, so the gain is less
overfitting rather than a better fit. Training takes 2 to 4% longer. On a
public scene (Mip-NeRF 360 `treehill`) the whole-window variant gave
+0.19 dB; the 20-step window has not been measured there.

The retired splats count towards `max_dead_fraction` (default 0.02). At 2% the
weight test therefore backs off a little at most refines. The numbers above
include that interaction.
