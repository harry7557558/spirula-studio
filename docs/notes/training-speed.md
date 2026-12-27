# Training speed

`--speed` trains for a share of the full run. The GUI shows it as **Training
speed**, above the step count it sets.

| level | steps | `--schedule-scale` | `--rate-boost` | `--rate-boost-steps` | `--reset-split-parent` | `--long-axis-split-opacity-k` |
|---|---|---|---|---|---|---|
| `quality` (default) | 30 000 | 1 | 1 | 0 | 0 | as set (0.5 0.55 15000) |
| `balanced` | 7 500 | 1/30 | 2 | 7 500 | 1 | 0.7 0.55 45000 |
| `fast` | 3 750 | 1/30 | 2 | 7 500 | 1 | 0.7 0.55 45000 |
| `ultrafast` | 1 000 | 1/30 | 2 | 7 500 | 1 | 0.7 0.55 45000 |

The steps are a share of the `quality` level's run: a quarter, an eighth and
a thirtieth, and the boost holds for a quarter. Any of the six given by hand
wins over the level. Projection, rasterization, the loss, regularizers,
batching, the splat cap and the colour and calibration corrections are as set.

In the GUI, picking a level sets all six again, and a run opened to resume
keeps its own.

Every level, `quality` included, also keeps a refine round relocating where
few splats are dead: `--min-relocate-fraction`, below.

## Why a short run needs its own schedule

Refinement is stated in steps: it starts at step 500, adds 5% every 100 steps
and reaches a million splats near step 4 500. A run of 1 000 steps on that
schedule ends with 168 000 splats on garden, and one of 3 000 is still adding
them when it stops.

Reaching the cap sooner is half of it. In a run that short the opacities are
what lag: the median splat is at 0.07 to 0.11 after 1 000 steps at the stock
rate, and 0.16 to 0.33 with four times the rate.

## `--schedule-scale`

Multiplies the step counts of `SS_SCHEDULE_STEP_FIELDS` in
`config/TrainConfig.h`: the refine interval, start and stop, the warm-ups of
the regularizers, of the bilateral grid and PPISP rates and of the background
noise, the SH band interval, the first step of the calibration warp, and the
steps over which a split's opacity factor rises.
Rates already follow `--num-iterations`, so they need nothing.

The refine interval stops at 10 steps (`kMinRefineEvery`). Below that a round
grows by the rounds it stands for, so the cap is reached at the same step: at
1/30 the stock 5% every 3.3 steps becomes 15.8% every 10, with the split share
of a round raised to match. Refining every 5 steps scored no better than every
10, and every 25 was worse.

Not scaled: `--validation-every`, `--steps-per-save`, the `step:value`
schedules, which name their steps, and the half-life of a splat's peak
contribution, which counts images seen.

`TrainerSession::load_dataset()` scales its own copy. `config.json` keeps the
step counts as set, beside `schedule_scale`, so a resumed run and a config
loaded into the GUI scale the same input once.

`--min-renders-per-refine` counts renders between two rounds. With a refine
interval ten times shorter it asks for ten times the images per step.

## `--rate-boost`

Multiplies the scale, rotation and colour rates by `b` and the opacity rate by
`b²`. Position is left alone.

Garden, 1 000 steps, stock schedule compressed to fit, LPIPS-A:

| change | LPIPS-A |
|---|---|
| none | 0.264 |
| opacity ×2 | 0.233 |
| opacity ×4 | 0.219 |
| position ×2 | 0.277 |
| position ×4 | 0.308 |
| scale, rotation, colour ×2 and opacity ×4 | 0.206 |

Scale at four times was worse than at two. Raising opacity, rotation or colour
further changed nothing.

The boost is for a model far from converged. Held for a whole run of 30 000
steps it leaves LPIPS-A where it was and costs PSNR: 0.30 dB on train with the
stock schedule. `--rate-boost-steps` holds it for that many steps and fades it
out over as many again; 0 holds it throughout. `--schedule-scale` does not
touch this count.

## `--reset-split-parent`

A split writes one half over its parent and the other into a new slot. The new
half starts with empty optimizer moments. The parent's half used to keep the
parent's: a momentum that points where the unsplit splat was heading, and step
sizes fitted to it. With the option on, both halves start over.

Change against the same run without it, mean of garden, bicycle, counter and
train:

| run | LPIPS-A | PSNR |
|---|---|---|
| `ultrafast` | -0.0064 | +0.12 |
| `fast` | -0.0034 | +0.11 |
| `balanced` | -0.0019 | +0.07 |
| 30 000 steps, stock schedule | +0.0001 | +0.01 |

The short levels set it and the full run is left as it was. On CUDA, garden
at `ultrafast` goes from 26.47 to 26.56 dB.

## The split's opacity factor

`--long-axis-split-opacity-k a b n` gives each half of a split `k` times its
parent's opacity, with `k` going from `a` to `b` over `n` steps. The stock run
rises from 0.5 to 0.55 over 15 000. The short levels start at 0.7 and fall to
0.55 over 45 000 steps of the unscaled schedule, which is 1 500 of their own.

Opacities are what lag in the first thousand steps, and a split at 0.5 dims
the place it refines. Change against the level without it, with
`--reset-split-parent` and the first form of `--min-relocate-fraction` on:

| level | garden | bicycle | counter | train | mean LPIPS-A | PSNR |
|---|---|---|---|---|---|---|
| `ultrafast` | +0.0020 | -0.0109 | -0.0059 | -0.0123 | -0.0067 | +0.09 |
| `fast` | +0.0012 | +0.0008 | -0.0021 | -0.0003 | -0.0001 | -0.03 |
| `balanced` | +0.0001 | +0.0000 | -0.0004 | -0.0001 | -0.0002 | -0.01 |

Garden is the exception, and the scene the first pass at this was tuned on.
Starting at 0.8, or holding 0.7 for all 1 000 steps, scores as 0.7 falling
does. Falling over 3 000 steps instead of 1 500 changes nothing at `fast`.

The fall is counted in steps, so a level trained longer ends on the full
run's factor.

## `--min-relocate-fraction`

A refine round relocates the dead splats: too faint, or contributing too
little to any image. This option is the least share of the splats a round
relocates. Where the dead are fewer, live splats make up the rest, cheapest to
remove first, and go where the same draw would split for a new splat. It is
0.02 for every level.

The cost of removing a splat is the mean square of `o * dL/do`: the loss
change of taking its opacity `o` to zero, with the squared gradient standing
in for the curvature. This is InstantGS's pruning score. The optimizer already
holds it: its second moment of the opacity logit's gradient, bias-corrected
and divided by `(1 - o)^2`, is that number, so nothing is accumulated and no
buffer is kept between rounds. In a round that tops up, one kernel writes a
float per splat into the round's arena and a radix select finds the cut
(`relocation_cost_kernel`, `densify_relocation_cost`).

A splat is judged after 100 optimizer steps, or two refine intervals if that
is longer, and above 0.05 opacity. The live ones moved do not count as dead,
so `--max-dead-fraction` sees what it saw.

Three rules bound it:

- The share falls linearly from its value at step 0 to nothing at the last
  round.
- A round tops up only while the weight test stands at `--min-weight`. Once
  `--max-dead-fraction` has backed the test off, more splats wait to be
  recycled than a round takes.
- A run of more than 750 refine rounds, the count of `balanced`, spreads the
  same total over them (`kMinRelocateRounds`). A short level raised to 30 000
  steps refines every 10 steps, and 0.02 a round there moves thirty times the
  splat count: bicycle ends at 0.167 LPIPS-A, against 0.157 with the total
  kept and 0.158 with the option off.

The first form moved a share of the live splats on top of the dead ones.
30 000 steps, stock schedule, LPIPS-A and PSNR:

| share on top of the dead | bicycle | | counter | |
|---|---|---|---|---|
| off, two runs | 0.1625, 0.1626 | 27.31, 27.30 | 0.1274, 0.1276 | 29.85, 29.83 |
| 0.003, held | 0.1590 | 27.41 | 0.1275 | 29.80 |
| 0.006, held | 0.1586 | 27.47 | 0.1279 | 29.73 |
| 0.01, held | 0.1603 | 27.46 | 0.1280 | 29.73 |
| 0.003, first half only | 0.1594 | 27.39 | 0.1270 | 29.85 |
| 0.003, falling as a square | 0.1610 | 27.32 | 0.1275 | 29.83 |
| 0.003, falling | 0.1594 | 27.39 | 0.1275 | 29.82 |
| 0.006, falling | 0.1582 | 27.42 | 0.1270 | 29.83 |
| 0.012, falling | 0.1566 | 27.47 | 0.1271 | 29.80 |
| 0.024, falling | 0.1580 | 27.50 | 0.1277 | 29.75 |

Held, it costs counter PSNR, and falling it does not. A share on top is still
the wrong shape for a scene with splats to spare: kitchen's rounds find 1 to
3% of the splats dead through step 20 000, where bicycle's find 0.1% from step
15 000 on. Topping the dead up to the share, and not at all past the dead
limit, leaves such a scene to the stock run:

| form | bicycle | | kitchen | |
|---|---|---|---|---|
| off | 0.1625, 0.1626 | 27.31, 27.30 | 0.0831, 0.0829, 0.0835, 0.0836 | 33.05, 33.06, 33.00, 32.98 |
| 0.01 on top of the dead, falling | 0.1570 | 27.48 | 0.0836, 0.0835 | 33.01, 32.94 |
| topped up to 0.02 | 0.1573, 0.1576 | 27.47, 27.46 | 0.0835, 0.0835 | 33.05, 33.02 |
| and not past the dead limit | 0.1581, 0.1583 | 27.44, 27.41 | 0.0837, 0.0840 | 33.07, 33.02 |

In the last form kitchen moves 2 219 splats by cost in the whole run, room
1 528 and counter 705. Kitchen's runs without the option span 0.0007 LPIPS-A
and 0.08 dB, so its rows differ by little more than its noise; the last form
is the one that cannot cost it anything.

The share, in the last form, LPIPS-A at 30 000 steps:

| share | bicycle | garden | train | huerstholz |
|---|---|---|---|---|
| off | 0.1625 | 0.0932 | 0.0876 | 0.3795 |
| 0.01 | 0.1594 | 0.0906 | 0.0861 | 0.3730 |
| 0.02 | 0.1582 | 0.0902 | 0.0865 | 0.3673 |

On the equirectangular walk of the 360 section 0.01 and 0.02 read the same:
0.2580 and 0.2613 against 0.2610 and 0.2600, and 0.2636 without.

At the short levels the option is worth 0.002 LPIPS-A at `ultrafast`, 0.008
and 0.17 dB at `fast`, and 0.005 and 0.12 dB at `balanced`, mean of four
scenes.

## Measurements

Ten scenes at their usual sizes (bicycle, garden, sedan and london at a
quarter, counter, kitchen and room at half, train, drjohnson and huerstholz
as shipped), every eighth image held out, one million splats (three for
london), one image per step (two for london), Vulkan on an RTX 5070. "Stock"
is the default schedule cut to the same number of steps, without the options
of this note. Three runs of garden differ by at most 0.002 LPIPS-A and
0.07 dB. London at `ultrafast` is the mean of three runs, which read 0.355 to
0.369.

LPIPS-A, aligned and colour-corrected:

| scene | `ultrafast` | stock, 1 000 | `fast` | stock, 3 750 | `balanced` | stock, 7 500 | `quality` |
|---|---|---|---|---|---|---|---|
| bicycle | 0.297 | 0.616 | 0.185 | 0.377 | 0.165 | 0.225 | 0.158 |
| garden | 0.175 | 0.452 | 0.111 | 0.218 | 0.099 | 0.124 | 0.090 |
| counter | 0.205 | 0.308 | 0.154 | 0.198 | 0.143 | 0.153 | 0.128 |
| kitchen | 0.130 | 0.209 | 0.096 | 0.117 | 0.089 | 0.095 | 0.084 |
| room | 0.206 | 0.329 | 0.153 | 0.209 | 0.142 | 0.154 | 0.132 |
| train | 0.246 | 0.380 | 0.141 | 0.219 | 0.111 | 0.141 | 0.086 |
| drjohnson | 0.323 | 0.469 | 0.195 | 0.310 | 0.166 | 0.206 | 0.147 |
| sedan | 0.293 | 0.341 | 0.223 | 0.261 | 0.204 | 0.231 | 0.194 |
| huerstholz | 0.639 | 0.799 | 0.490 | 0.635 | 0.424 | 0.509 | 0.367 |
| london | 0.360 | 0.474 | 0.254 | 0.329 | 0.228 | 0.256 | 0.199 |
| mean | 0.287 | 0.438 | 0.200 | 0.287 | 0.177 | 0.209 | 0.159 |

PSNR:

| scene | `ultrafast` | stock, 1 000 | `fast` | stock, 3 750 | `balanced` | stock, 7 500 | `quality` |
|---|---|---|---|---|---|---|---|
| bicycle | 24.74 | 21.95 | 26.67 | 24.18 | 27.18 | 26.04 | 27.43 |
| garden | 26.53 | 23.63 | 28.32 | 26.03 | 28.79 | 27.97 | 29.24 |
| counter | 26.65 | 24.76 | 28.58 | 27.32 | 29.00 | 28.71 | 29.82 |
| kitchen | 28.62 | 26.35 | 31.13 | 29.73 | 32.01 | 31.52 | 33.04 |
| room | 29.11 | 26.71 | 31.75 | 30.04 | 32.28 | 31.82 | 32.92 |
| train | 22.65 | 20.93 | 25.53 | 24.11 | 26.39 | 25.89 | 27.55 |
| drjohnson | 27.12 | 24.61 | 30.46 | 27.72 | 31.25 | 30.18 | 31.90 |
| sedan | 25.28 | 24.68 | 26.21 | 25.67 | 26.37 | 26.10 | 26.49 |
| huerstholz | 17.96 | 17.17 | 19.20 | 18.27 | 19.78 | 19.19 | 20.42 |
| london | 24.02 | 22.77 | 25.50 | 24.77 | 25.90 | 25.76 | 26.42 |
| mean | 25.27 | 23.36 | 27.33 | 25.78 | 27.90 | 27.32 | 28.52 |

Training time in seconds:

| scene | `ultrafast` | stock, 1 000 | `fast` | stock, 3 750 | `balanced` | stock, 7 500 | `quality` |
|---|---|---|---|---|---|---|---|
| bicycle | 9 | 5 | 36 | 20 | 70 | 53 | 269 |
| garden | 10 | 5 | 38 | 23 | 76 | 59 | 293 |
| counter | 16 | 8 | 57 | 37 | 116 | 100 | 496 |
| kitchen | 14 | 8 | 55 | 40 | 110 | 101 | 473 |
| room | 13 | 7 | 49 | 30 | 96 | 76 | 390 |
| train | 10 | 4 | 36 | 22 | 71 | 59 | 276 |
| drjohnson | 9 | 5 | 36 | 22 | 71 | 54 | 274 |
| sedan | 13 | 13 | 43 | 45 | 88 | 87 | 349 |
| huerstholz | 19 | 12 | 72 | 57 | 145 | 137 | 585 |
| london | 41 | 16 | 155 | 88 | 310 | 255 | 1253 |
| mean | 15 | 8 | 58 | 38 | 115 | 98 | 466 |

At equal steps a level is 15 to 34% lower in LPIPS-A than the stock schedule
and takes 1.2 to 1.9 times as long, since it trains the full splat count from
step 200 on. At equal quality it takes about half the time: `ultrafast` is
where the stock schedule is after 3 750 steps (the same LPIPS-A, 0.5 dB lower)
in 0.4 of its time, and `fast` is past where it is after 7 500 (4% lower, the
same PSNR) in 0.6.

Against the full run, `balanced` is 12% higher in LPIPS-A (4 to 28%) and
0.6 dB lower in a quarter of the time, `fast` 26% and 1.2 dB in an eighth, and
`ultrafast` 81% and 3.3 dB in a thirtieth.

Peak VRAM is that of the full run on average and within 3% on every scene:
410 to 570 MiB at a million splats and 1.5 GiB at three.

CUDA scores and times the same: garden reads 26.59 dB in 10 s at `ultrafast`
and 28.25 dB in 39 s at `fast`, against 26.53 and 28.32 on Vulkan.

The full run without and with `--min-relocate-fraction`, each a mean of its
runs: two to four without, one or two with.

| scene | LPIPS-A, without | with | PSNR, without | with |
|---|---|---|---|---|
| bicycle | 0.1625 | 0.1582 | 27.30 | 27.43 |
| garden | 0.0932 | 0.0902 | 29.23 | 29.24 |
| counter | 0.1274 | 0.1276 | 29.85 | 29.82 |
| kitchen | 0.0833 | 0.0838 | 33.02 | 33.04 |
| room | 0.1317 | 0.1325 | 32.89 | 32.92 |
| train | 0.0876 | 0.0865 | 27.55 | 27.55 |
| drjohnson | 0.1489 | 0.1474 | 31.85 | 31.90 |
| sedan | 0.1958 | 0.1945 | 26.47 | 26.49 |
| huerstholz | 0.3795 | 0.3673 | 20.32 | 20.42 |
| london | 0.1990 | 0.1994 | 26.43 | 26.42 |
| mean | 0.1609 | 0.1587 | 28.49 | 28.52 |

With the option the full run is 1.3% lower in LPIPS-A on average and 0.03 dB
higher, in the same time: about 3% lower on bicycle, garden and huerstholz,
1% on train, drjohnson and sedan, and unchanged on london. Counter, kitchen
and room are the stock run, as above, and their columns differ by their
spread over runs: room reads 0.1311 to 0.1326 without the option and 0.1321
and 0.1329 with it.

## Training longer

A level whose step count is raised by hand keeps its schedule scale, its boost
and its other options, so it lands on the next level's result, and past
`balanced` it keeps improving: raised to 15 000 steps it reads 0.159 on
bicycle, between the 0.165 of `balanced` and the 0.157 below. At 30 000 steps
it is the quick schedule against the full run:

| scene | LPIPS-A, stock | `quality` | level at 30 000 | PSNR, stock | `quality` | level at 30 000 |
|---|---|---|---|---|---|---|
| bicycle | 0.163 | 0.158 | 0.157 | 27.30 | 27.43 | 27.58 |
| garden | 0.093 | 0.090 | 0.090 | 29.23 | 29.24 | 29.43 |
| counter | 0.127 | 0.128 | 0.129 | 29.85 | 29.82 | 29.71 |
| kitchen | 0.083 | 0.084 | 0.084 | 33.02 | 33.04 | 32.87 |
| room | 0.132 | 0.132 | 0.134 | 32.89 | 32.92 | 32.79 |
| train | 0.088 | 0.086 | 0.084 | 27.55 | 27.55 | 27.54 |
| drjohnson | 0.149 | 0.147 | 0.144 | 31.85 | 31.90 | 32.14 |
| sedan | 0.196 | 0.194 | 0.192 | 26.47 | 26.49 | 26.60 |
| huerstholz | 0.380 | 0.367 | 0.359 | 20.32 | 20.42 | 20.61 |
| london | 0.199 | 0.199 | 0.199 | 26.43 | 26.42 | 26.39 |
| mean | 0.161 | 0.159 | 0.157 | 28.49 | 28.52 | 28.57 |

Raised to 30 000 steps a level is 2.3% lower in LPIPS-A than the stock run
on average and 0.08 dB higher: ahead by 3 to 5% and 0.2 to 0.3 dB on bicycle,
garden, drjohnson and huerstholz, and behind by about 1% and 0.10 to 0.15 dB
on counter, kitchen and room.

Two things hold it there. The boost fades: held for all 30 000 steps it cost
0.1 dB on average and 0.4 dB on train, and with no boost at all the quick
schedule lost to the stock one, 0.097 against 0.093 on garden. The likely
reason is that splats placed in the first 200 steps go where an early, blurry
error map points, and that recycling moves them only at the higher rates. And
`--min-relocate-fraction` spreads its total over the rounds of a long run.

`quality` stays on the stock schedule: the quick one is ahead on average at
this length and behind on the three indoor scenes, from one run each.

## Other settings

Garden, `fast` against the stock schedule at 3 750 steps, LPIPS-A:

| setting | `fast` | stock |
|---|---|---|
| defaults | 0.111 | 0.218 |
| `--floater-suppression moderate` | 0.114 | 0.221 |
| `--primitive 2dgs` | 0.127 | 0.260 |
| bicycle at full size (16 MP), progressive resolution | 0.361 | 0.567 |

At 16 MP the splat budget of the half-size stage holds growth back as it does
in a full run, and the times are 227 s against 210 s. `--primitive 3dgut` and
`mip` at `ultrafast` score 0.169 and 0.174 on garden, against 0.175.

## 360 captures

A walk of 167 equirectangular panoramas trained as cube faces, and a
dual-fisheye capture of 357 images, both at a quarter size.
"Stock, 30 000" is the full run without `--min-relocate-fraction`. Both full
runs of the walk are a mean of two: its PSNR reads 24.70 and 24.90 with the
option and 24.86 and 24.82 without.

LPIPS-A:

| scene | `ultrafast` | `fast` | `balanced` | stock, 3 750 | `quality` | stock, 30 000 |
|---|---|---|---|---|---|---|
| equirectangular | 0.377 | 0.297 | 0.270 | 0.395 | 0.261 | 0.264 |
| dual fisheye | 0.286 | 0.204 | 0.175 | 0.302 | 0.166 | 0.168 |

PSNR:

| scene | `ultrafast` | `fast` | `balanced` | stock, 3 750 | `quality` | stock, 30 000 |
|---|---|---|---|---|---|---|
| equirectangular | 23.66 | 24.68 | 24.90 | 23.65 | 24.80 | 24.84 |
| dual fisheye | 22.83 | 24.11 | 24.63 | 22.96 | 24.91 | 24.90 |

Training time in seconds:

| scene | `ultrafast` | `fast` | `balanced` | stock, 3 750 | `quality` | stock, 30 000 |
|---|---|---|---|---|---|---|
| equirectangular | 33 | 135 | 287 | 53 | 1164 | 1143 |
| dual fisheye | 12 | 45 | 91 | 30 | 350 | 350 |

## What did not help

Garden unless noted. Repeats differ by about 0.001 LPIPS-A.

- **A sharper refine score.** `--densify-score-power` 0.5 and 1 against 0.2 at
  1 000 steps: 0.210 and 0.220 against 0.206.
- **Seeding every splat at step 0** (`--min-init-fraction 1`): 0.226 against
  0.206.
- **Initial opacity** (0.3, 0.5, 0.8), **no opacity or scale regularizer, no
  noise**: all within noise.
- **Stopping refinement earlier** (at 70% of the run) and **dropping the rates
  earlier** (from 70%): 0.209 and 0.210 against 0.206.
- **Adam's decay rates, fixed or scheduled.** Mean of four scenes, beside
  `--reset-split-parent`. A first-moment decay of 0.7 instead of 0.9 gains
  0.003 at 1 000 steps and nothing at 3 750 or 7 500. A second-moment decay
  of 0.99 instead of 0.999 gains 0.002 at 3 750 and at 7 500 and loses 0.003
  at 1 000; over 30 000 steps it loses 0.004 on garden, and rising from 0.99
  to 0.999 over the first half still loses 0.001 on garden and bicycle. The
  first rising from 0.7 to 0.9 over half of a 1 000-step run scores as 0.7
  throughout, and over half of a full run it leaves garden where it was. Each gains about 1% at one length and loses at another, so
  neither is a setting.
- **Farther or rounder split children** (0.87 σ apart instead of 0.5, or not
  shrunk across the split): within noise, or 0.006 worse.
- **Progressive resolution at this size** (1.1 MP): from half size the same,
  from quarter size 0.005 worse, and 10% faster at most, since the splat count
  sets the step time.
- **Fewer SH bands** in the shortest run: degree 1 and 2 against 3 are 0.009
  and 0.004 worse at 1 000 steps, for a tenth less time.
- **Two images per step** scores 0.155 against 0.182 at 1 000 steps and takes
  20 s against 10 s: the same trade as more steps
  ([batch-size.md](batch-size.md)).
- **Fewer splats** in the shortest run: half a million against a million is
  0.236 against 0.182 at 1 000 steps, in 7 s against 10 s.
- **A schedule that follows the run length** (1/8 for `fast`, 1/4 for
  `balanced`) against 1/30 for all: within 0.002 either way on garden,
  counter, train and london, 0.007 worse on bicycle, whose sparse seed has the
  most growing to do, and 4 to 7% faster. One recipe was kept, which also
  makes a step count raised by hand the next level.
- **A longer settle** after the last refine round (8% of the run instead of 83
  steps): within noise.

Tried on top of the levels as first measured, mean of garden, bicycle, counter
and train at `ultrafast` unless noted. Four-scene means repeat to about 0.0015.

- **Multi-way splits.** A drawn splat split four ways in one round, each piece
  along its own long axis: 0.002 lower. Eight ways: 0.002 higher. Four ways
  with a milder opacity factor (0.7 a split) is 0.008 lower, but a plain split
  at 0.7 is 0.0075 lower by itself, and at `fast` the four-way one is 0.003
  higher.
- **Detail-frequency votes** after perf-gs. A per-pixel frequency from the
  photo (gradient energy over variance in a window), compared with each
  splat's footprint in the fused optimizer kernel. Weighting the split draw by
  how coarse a splat is for its pixels: 0.001 to 0.003 higher. Relocating the
  ones finer than their pixels: no change. Weighting the error map by the
  frequency: no change.
- **An opacity ceiling** of 0.8 while splats are added: 0.001 lower.
- **Updating only the splats a step renders**: 0.008 higher on garden.
- **Averaging opacity and scale over the last steps**: no change.
- **A higher rate for a splat's first steps**, beside `--reset-split-parent`:
  0.001 lower and 0.12 dB higher. Left out: one more schedule in the fused
  kernel for that.
- **A higher weight floor** (`--min-weight` 0.08 against 0.05) at `fast`: no
  change.

## The two references

[InstantGS](https://github.com/jonggul2/InstantGS) and
[perf-gs](https://github.com/electronicarts/perf-gs) train for 1 000 and 3 000
steps. What they share with this recipe is growth that ends early and higher
scale and rotation rates. perf-gs also doubles the position rate, which is
worse here.

Taken from InstantGS: a split parent restarts its optimizer moments, and
splats are ranked for removal by the optimizer's second moment of the opacity
gradient. There it prunes up to a quarter of the splats at each of three
steps; here it fills a round's relocation where few splats are dead, and
fades.

Tried and left out, above: multi-way splits, perf-gs's structure-tensor votes
for splitting and pruning, an opacity ceiling, and weight averaging at the
end. Pruning by blend weight is what `--min-weight` already does. Not tried:
their loss terms (6·L2 beside SSIM) and InstantGS's cut of each splat's
footprint, which trades quality for time on every step.
