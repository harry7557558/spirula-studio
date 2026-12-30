# Images per step

`--train-batch-size 0` (the default) picks how many images a training step uses
before training starts, from the number of training images. It stays there for
the whole run.

## What more images per step do

A step averages the gradient over its images, so two images per step for 30 000
steps show the model 60 000 images. That is nearly all there is to it: one image
per step for 60 000 steps gives the same model, a little slower. So the batch
size is a budget of images, and the question is whether a capture can use more.
Splitting a budget unevenly (more images early, late, or in a ramp) does worse
than keeping it constant.

Two images per step against one take 1.8 to 2 times as long. The target is one
for the Mip-NeRF 360 scenes, where doubling gains under 3% LPIPS-A.

## The rule

`BatchRule` in `app/BatchSize.h` rounds `images / --batch-reference` (800)
raised to the power `--batch-exponent` (1), with a minimum of 1.
`--min-renders-per-refine` can raise that count
([render-counters.md](render-counters.md)). A positive `--max-train-batch-size`
caps the automatic result. Its default of `-1` leaves the result uncapped.
A positive `--train-batch-size` sets the count directly. The number of
available training images bounds both choices.

`--batch-reference` also sets the peak-contribution half-life in steps for
splat recycling. Saved configs use `max_batch_per_epoch` as a fallback for
`batch_reference`. In scripts, use `--batch-reference`.

A resumed run picks again. One image per step trains on FPBO, which stores SH
and their Adam state in blocks of splats; a larger step stores them in blocks of
cells. `engine_leave_fused_path` converts a checkpoint of the first to the
second, in place on the device and a run of blocks at a time through host
memory. Without it, the resumed run starts from empty SH. A run on the second
layout stays on it.

## Measurements

Two images per step against one, 30 000 steps, held-out views, sorted by gain.
The overlaps are separate reconstructions from more or fewer video frames, not
thinned models: a thinned model keeps poses and tracks a sparse capture never
had.

| capture | images | LPIPS-A | PSNR | the rule |
|---|---|---|---|---|
| walk A, overlap 0.9 | 1425 | +8.2% | +0.39 | 2 |
| walk A, 0.8 | 658 | +5.3% | +0.21 | 1 |
| walk A, 0.7 | 439 | +4.6% | +0.23 | 1 |
| walk F, 0.9 | 528 | +4.3% | -0.09 | 1 |
| Playroom | 211 | +4.1% | +0.36 | 1 |
| walk E, 0.9 | 1812 | +4.0% | +0.12 | 2 |
| walk B, 0.9 | 869 | +4.0% | +0.29 | 1 |
| Train | 282 | +3.9% | -0.02 | 1 |
| Truck | 236 | +3.7% | +0.14 | 1 |
| walk C, 0.5 | 231 | +3.6% | -0.28 | 1 |
| DrJohnson | 247 | +3.2% | +0.31 | 1 |
| walk D, 0.9 | 902 | +3.2% | +0.22 | 1 |
| walk G, 0.9 | 675 | +3.0% | -0.03 | 1 |
| walk B, 0.8 | 408 | +2.4% | +0.11 | 1 |
| walk C, 0.7 | 376 | +2.3% | -0.52 | 1 |
| walk A, 0.5 | 255 | +1.2% | -0.13 | 1 |
| fisheye walk, 0.5 | 930 | +1.1% | -0.16 | 1 |
| fisheye walk, 0.3 | 570 | +1.0% | -0.32 | 1 |
| walk B, 0.7 | 273 | +0.6% | -0.14 | 1 |
| walk E, 0.5 | 375 | +0.5% | -0.08 | 1 |
| walk B, 0.5 | 160 | -2.2% | -0.12 | 1 |
| walk G, 0.5 | 112 | -2.4% | -0.09 | 1 |
| walk F, 0.5 | 116 | -3.9% | -0.33 | 1 |
| walk D, 0.5 | 151 | -5.8% | -0.58 | 1 |

At least 4% LPIPS-A and a higher PSNR is a fair price for nearly twice the time.
By that, the count is right on 21 of the 24. Its three misses have 211 to 658
images and gain 4.1 to 5.3%; the sparse captures mostly lose. Mip-NeRF 360:
bicycle -0.1%, bonsai +1.7%, counter +1.5%, room +2.7%, stump -3.2%. Single runs
differ by about 0.5% LPIPS-A and 0.08 dB from the seed alone.

Past two images: going from two to four gained another 3 to 7% on three walks of
1425 to 2622 images.

## The late rate drop

Position and scale rates decay over a run; rotation, opacity and color rates did
not, so with one image per step the model keeps following the last few images to
the end. They now fall to `--late-lr-scale` (0.1) of their value over the last
part of the run, from `--late-lr-start` (0.85). It costs no time. At one image
per step it gave 0.1 to 2.6% LPIPS-A and +0.10 to +0.43 dB on 10 captures of 182
to 1425 images, and next to nothing on one of 90.

Where it starts, on walk A:

| start of the drop | LPIPS-A | PSNR |
|---|---|---|
| 0 | 8.0% worse | -0.44 |
| 0.3 | 1.9% worse | +0.13 |
| 0.5 | 2.0% better | +0.38 |
| 0.7 | 2.3% better | +0.42 |
| 0.85 | 2.8% better | +0.43 |

Averaging the weights over the last 2500 steps does the same (+0.39 dB) and does
not add to it.

## What did not work

| idea | why not |
|---|---|
| the share of points in three images that a fourth sees, and the share of the scene an image shows | tells well whether two images help at all, but says yes to gains of 3 to 4%: 20 of the 24 right at a 4% bar, 22 at 3% (the count: 21 and 17) |
| holding back training images, scored early beside their neighbors | reads 0.1 to 0.2 dB (safe) where two images lose 0.3 to 0.5 dB; Playroom read 0.18 or 1.39 dB depending on the images picked |
| the same images again after they join training | DrJohnson, which gains, reads higher than stump, which loses |
| images until one shows a typical splat, by the tracks or by the splats' peak weights | says how large the scene is, not whether it is covered |
| total training pixels | a capture at half resolution gains just as much |
| agreement of Adam's gradient averages | follows the image count, at the noise floor on dense captures |

Scaling the learning rates with the batch size also did not help: half rates at
four images per step, or half, quarter and double rates at one, are all worse.
