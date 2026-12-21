# Progressive training resolution

Training can start on smaller images and step up to full resolution as the
run goes on. Early steps then settle the coarse shape and colours more cheaply,
and later steps spend full-resolution time on detail.

## On, off and automatic

`progressive_resolution` has three states. Left unset (the default), it turns
on only for large images, as below. On the command line:

```text
spirula train --data DATASET --progressive-resolution true
spirula train --data DATASET --progressive-resolution false
```

Unset, `progressive_resolution_min_pixels` (default 1920) takes the place of
`progressive_resolution_start`. Images are halved while their short side is at
least that many pixels, the same rule `loss_scale_min_pixels` uses for loss
scales, and the result is the first divisor:

| Short side | First stage |
|---|---|
| below 1,920 | none: full size throughout |
| 1,920 to 3,839 | 1/2 |
| 3,840 to 7,679 | 1/4 |

The short side is the median over the training views as they render, so
split wide-lens faces count rather than the source image. `0` keeps an unset
setting off. A manual `progressive_resolution_schedule` is used whenever the
setting is not `false`.

"Full resolution" means the size the dataset is loaded at. Progressive
resolution applies on top of **Training resolution divisor**, so a run at 1/2
with progressive resolution starting at 1/4 begins at 1/8 of the files' size.

## The schedule

**Automatic.** `progressive_resolution_start` (default 4) is the first divisor
when the setting is `true`;
it halves stage by stage down to full size. `progressive_resolution_full_at`
(default 0.3) is the fraction of the run by which full size is reached. Each
earlier stage is half as long as the one after it, because a step at twice the
resolution costs about four times as much. With the defaults on a 30,000-step
run:

| Steps | Image size |
|---|---|
| 0 to 3,000 | 1/4 of each side |
| 3,000 to 9,000 | 1/2 |
| 9,000 to the end | full |

A start of 8 adds a 1/8 stage first: on 30,000 steps with `full_at` 0.3, the
switches fall at about 1,286, 3,857 and 9,000.

**Manual.** `progressive_resolution_schedule` replaces the automatic stages
with your own `step:divisor` pairs, for example `0:4, 2000:2, 6000:1`. Divisors
may only shrink, and any whole divisor from 1 to 64 is allowed. A schedule whose
first step is not 0 starts at its first divisor. Leave it empty to use the
automatic stages.

## Equal passes per image

Resolution changes only between epochs, full passes in which every training
image is used once. A switch requested at a given step moves to the nearest
epoch boundary, so every image is trained the same number of times at each
resolution. The run log lists the planned stages when training starts and
each switch when it happens, at the planned step. An epoch that would run past
a switch ends there: this happens when batch packing makes a pass slightly
uneven, and after resuming from a checkpoint saved mid-epoch, so a resumed run
switches on the same steps as one that was never interrupted.

With disk streaming (`cache_images disk`), steps decode in parallel and are
used as they finish. Near a boundary, the steps still in the prefetch pipeline
(a few dozen at most) can therefore interleave across the switch. Each image
still gets exactly one pass per epoch at that epoch's size.

## Splat budget

Splats grow by about 5% every 100 steps until they reach the maximum (**Max
splats**, `cap_max`). With the default settings that happens around step 5,000,
well before full resolution at step 9,000. Every splat would then be placed
from blurred images, where the error that guides placement shows only the
coarse shape. After the cap, only nearly transparent splats are ever moved, so
the solid ones placed early stay where they landed.

**Grow splats with resolution** (`progressive_splat_budget`, on by default
with progressive resolution) holds each stage below a limit and raises it at
each switch.

**Automatic** (the default) spreads the limits from the starting point count,
the seed cloud the run begins with, to **Max splats**, raising them by the same
factor at each stage and reaching the maximum at full resolution. Growth is
multiplicative, so equal factors are equal shares of the growing. With 1.1
million starting points and a 4 million maximum:

| Stage | Steps (defaults) | Growth may reach |
|---|---|---|
| 1/4 | 0 to 3,000 | about 1.7 million |
| 1/2 | 3,000 to 9,000 | about 2.6 million |
| full | 9,000 on | 4 million |

The trainer uses the exact count after seeding, and logs it with the limits
when training starts. The GUI shows the same preview below the setting: the
point count of the seed cloud when one is set, else the dataset's sparse points
once it is open. A seed at or above the maximum holds nothing back.

**Manual, per stage** gives one box per resolution stage. Each takes a splat
count (`500000`), a fraction of the maximum (`0.25`) or a percentage (`25%`);
a blank box uses the automatic value. Limits may only grow from stage to stage,
and values above the maximum are clamped to it. Switching to manual fills the
boxes with the automatic values. On the command line,
`progressive_splat_budget_schedule` takes the same values separated by commas,
one per stage, for example `25%, 0.5, 4000000`; `step:splats` pairs such as
`0:25%, 3000:50%` set limits at explicit steps instead.

Growth waits at a stage's limit and resumes when the next stage begins. Stage
switches move to whole passes over the dataset, and the limits move with them;
two stages that land on the same pass keep the later limit.

Growth stops at `refine_stop_iter` (14,000 by default) or at the run length
minus `refine_stop_num_iter`, whichever is later. A ceiling that rises after
that point is never reached, and the run log says so when training starts.
The time and GPU memory forecasts replay the same ceilings.

Whether the budget improves a given scene is best judged by two runs that
differ only in this setting, compared on their held-out views.

**GPU memory.** Without the budget, growth reaches the maximum early, so a
maximum the GPU cannot hold fails within the first few thousand steps. With it,
the largest growth comes after the switch to full resolution, which is also
when each step's image buffers are largest. A maximum that does not fit then
fails late in the run, soon after the switch. The GPU memory forecast projects
the later image buffers and splat ceilings before the switch; its uncertainty
is largest before those resolutions and counts have been measured.

## What changes, and what does not

- Each training batch's colour images are area-filtered down, and the camera
  intrinsics are scaled to match exactly. For wide lenses that are split into
  pinhole faces, the faces render smaller and the source camera, including
  fitted lens models, is scaled with its image.
- Masks, depth and normal maps are left as they are; the loss already samples
  them at their own resolution.
- Evaluation, the image comparison view and exported results always use the
  full loaded size.
- With `cache_images cpu` (images held in RAM), the smaller copies are
  prepared while images load, which costs about a third more RAM at a start
  divisor of 4. Each copy is released once its stage has passed.
- With `cache_images disk` (the default) and `cache_downscaled_images` enabled,
  a coarse stage loads each JPEG or PNG from the coarsest downscaled copy that
  covers it, in `images_2/`, `images_4/` ... beside the image folder (the
  Mip-NeRF 360 layout; [Resolution](datasets.md#resolution) has the details).
  Without a cap or a fractional divisor that is the stage's exact size. The
  first load writes the copy; later passes and later runs decode it instead
  of the original. 8-bit copies are JPEG at quality 95, 16-bit and alpha
  images keep a PNG. A file already there is used when its size fits and is
  never overwritten. Spirula marks the folders it writes, and image discovery
  skips marked folders. Disable `cache_downscaled_images` to avoid these
  writes and train on pixels filtered straight from the originals. EXR and
  TIFF are not cached.
- Densification measures splat size as a fraction of the frame, so its limits
  mean the same at every resolution. How many splats it may add follows the
  splat budget above.
- Resuming a stopped run continues the schedule from the checkpoint's step.

**Forecasting.** ETA integrates the planned resolution stages and splat
ceilings, including its provisional estimate before the first fitted window.
Memory projects per-pixel buffers and arena slices at the later
sizes, and the graph includes each resolution boundary. Measurements use the
batch's actual divisor because disk prefetch can deliver batches out of order
near a switch. Retained allocations are associated with the finest size seen,
so a late coarse batch cannot rescale them a second time.

The cost of an unseen resolution is still an extrapolation. Loading stalls,
changes in visible splats, and mixed camera sizes can differ from the fitted
pixel scaling law. See `docs/notes/train-forecast.md` for the model and its
measured errors. A projected low risk is not a guarantee that a run fits.

## Settings reference

| Setting | Default | Meaning |
|---|---|---|
| `progressive_resolution` | unset | `true` or `false`; unset turns it on for large images. |
| `progressive_resolution_start` | `4` | First divisor when `true`; a power of two of at least 2. |
| `progressive_resolution_min_pixels` | `1920` | When unset: halve while the short side is at least this; `0` is off. |
| `progressive_resolution_full_at` | `0.3` | Fraction of the run by which full size is reached. |
| `progressive_resolution_schedule` | empty | Manual `step:divisor` stages; replaces the automatic ones. |
| `progressive_splat_budget` | `true` | Hold splat growth below a limit per stage. |
| `progressive_splat_budget_schedule` | empty | Empty is automatic; else one limit per stage (count, fraction or percent), or `step:splats` pairs. |

The schedule and the budget are `src/data/ResolutionSchedule.h`; the batches
are built by `DataManager` (`src/data/DataManager.cpp`), and the plan is logged
by `TrainerSession` (`src/app/TrainerCore.cpp`). The engine applies the
ceilings through `densify_cap_at` in `src/engine/EngineConfig.h`, which the
forecast in `src/app/TrainForecast.h` replays.

## Absolute image size limit

`--max-resolution 3840` limits each image's longest side to 3840 pixels;
`0` (default) leaves it unlimited. Smaller images are never enlarged.
For mixed 7680 × 4320 and 3840 × 2160 input, both train at 3840 × 2160.

The resolution divisor is applied first, then the cap, each using
`downscale_rounding_mode`. Progressive stages further divide those fitted
dimensions with floor rounding. Intrinsics follow the realized dimensions.
The cap also applies to evaluation and mesh cameras. Forecasts use these
fitted images as their base; their pixel ratios describe progressive stages.

The integer-divisor disk cache stores the divisor-only images, independent
of the cap, so capped and uncapped runs share `<image_dir>_<d>/`. A capped
load reads the coarsest copy that still covers the cap, such as
`<image_dir>_<2d>/` once the cap is at most half the divisor's size, and
filters it the rest of the way; progressive stages can then reduce it further.
A cap alone uses `images_2/`, `images_4/` ... when it is at most half the
file's size per side; a milder cap decodes the original on every load.

## Disk cache measurement

Mip-NeRF 360 garden at full resolution: its 185 JPEGs of 5187 x 3361 with
the dataset's own `images_2/4/8` removed, Vulkan on an RTX 5070, default 3DGS
settings (30,000 steps, 1M cap, 1/2 size until step 9,016), 24 held-out views
(`--eval-mode interval`), `--sampling-seed 42` and empty caches. The earlier
binary cached the 1/2 stage as lossless PNG in a hidden folder; this one
writes JPEG q95 copies to `images_2/`.

| | PNG levels | JPEG `images_2/` |
|---|---:|---:|
| Copies on disk | 1.2 GB | 356 MB |
| First pass at 1/2 size, ~150 steps | 23.4 s, 76% waiting for data | 8.2 s, 29% |
| Rest of the 1/2 stage | 50.9 steps/s | 51.6 steps/s |
| Training total | 1,968.5 s | 1,935.9 s |
| alcc LPIPS-A / PSNR / SSIM | 0.2335 / 27.948 / 0.8468 | 0.2334 / 27.975 / 0.8470 |
| LPIPS-A / PSNR / SSIM | 0.2411 / 25.554 / 0.7855 | 0.2410 / 25.605 / 0.7858 |

Over the 24 views the paired differences are within about two standard
errors (alcc PSNR +0.027 +/- 0.027 dB, alcc LPIPS-A -0.0001 +/- 0.0003).
GPU training is not deterministic, so one pair of runs measures throughput,
not a quality change this small. Peak RSS was 5.1 GB for both.

Discovery regressions cover a dataset root with marked copies, nested
external image folders, direct input of a marked folder, unmarked
`<name>_<digits>` folders and the app's camera scan. `image_discovery_test`,
`downscale_cache_test`, `progressive_resolution_test` and `dataset_prep_test`
pass on CUDA and Vulkan.
