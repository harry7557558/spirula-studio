# SERV optimizer (`--optimizer serv`)

An opt-in replacement for Adam on the splat parameters, after
[SERV](https://juanrafaelsalas.github.io/serv/). Written from the paper's
equations and published constants; no code is taken from its GPL release.

## The rule

Per parameter, with decay 0.88:

    signed = 0.88 * signed + g
    total  = 0.88 * total  + |g|
    step   = rate * signed / total

The ratio is a vote in [-1, 1]: 1 when recent gradients agree, near 0 when they
cancel. Adam divides by an RMS over ~1000 steps, so a splat that rarely gets a
gradient keeps a large step; a vote only looks back ~8 observations.

| Parameter | Voted on | Step |
|---|---|---|
| position | gradient along each splat axis, times the extent there; one shared total | rate x extent, along the axes |
| rotation | world-space torque; one shared total | an angle |
| scale | each log axis | |
| opacity | the logit | clamped to [-7, 8] |
| DC colour | RGB, one shared total | |
| SH, lobes | each coefficient | |

A splat with no data gradient this step neither moves nor decays its sums. SH
applies that per coefficient. Regularizer gradients join before the vote.

Rates are the published v7 ones, set by `set_serv_rates` (TrainerCore.cpp):
scaled by `sqrt(7000 / iterations)`, position falling by `exp(-3.5 t)`, the rest
cooling to 12% over the second half. The `*_lr` options do not apply, except the
lobes' and the projective depth step's.

## State

`total` is stored squared in Adam's second-moment slot and `signed` in the
first, so `g1 / sqrt(g2)` is the vote. Buffers, the quantized codecs, densify
and the checkpoint layout are unchanged, and zeroed state is a valid start.

The update is one Slang file, `src/shaders/serv.slang`, used by both backends:

- **Vulkan**: `kServ`, a specialization constant in `fpbo.slang`,
  `optim_geometry.slang` and `optimizer.slang` (`fused_adam_qq`).
- **CUDA**: one extra instantiation each of the split path's geometry and
  quantized-SH kernels, with zero-grad and colour trust as runtime branches. The
  fused kernels stay Adam only, so `serv` forces the split path there.

The split path takes SERV at `quantization_level` 1 only, and throws otherwise.

## What differs from the paper

- Only the update rule is here. SERV's splitting, clearance, sheet and track
  priors are not: densification and losses stay this trainer's.
- SERV has degree-1 SH sharing the DC's total. Ours votes per coefficient.
- The position step is not capped by camera distance, and DC is not clamped.
- The denominator's epsilon is 1e-15, not scaled by the splat's mass.

## Tests

`fpbo_split_parity` (Vulkan: fused against split), `optimgeo_parity` and
`optim_parity` (CUDA against Vulkan) carry SERV rows; `train_config_test` checks
the schedule.
