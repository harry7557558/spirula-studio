# Spirula's own networks (`src/ssnet/`)

Two networks trained for this project, on the inference layer: a geometry
model (depth, normals, sky) and a masks model (a fixed set of classes). Both
ship as `.sswp` weight packs (`nn/io/WeightPack.h`), the only format read here.
An id downloads its pack from a release of
[spirula-vision-models](https://github.com/harry7557558/spirula-vision-models)
(`Release.h`), checked against its SHA-256. A file chosen with `spirula weights`
(`app/OwnWeights.h`) takes the download's place; one matching no published
hash draws a warning once and is used as it is. The weights are Apache-2.0, part
of them started from LingBot-Vision's backbone (`spirula --licenses`).

Every id downloads release v2026.12.27. The hashes of v2026.12.15 and
v2026.12.25, whose packs were geometry base and masks small, still name those
two ids, so a file of theirs chosen with `spirula weights` draws no warning.

| id | GUI name | pack | on device | GPU ms, 1008x653 / 960² (RTX 5070) |
|---|---|---|---|---|
| `spirula-geometry-base` | Spirula base, the default | 156 MB | 183 MB | 72 / 104 |
| `spirula-geometry-small` | Spirula small | 46 MB | 54 MB | 58 / 84 |
| `spirula-masks-base` | Spirula mask base, the 360 camera preset's | 156 MB | 183 MB | 72 / 104 |
| `spirula-masks-small` | Spirula mask small | 46 MB | 54 MB | 58 / 84 |

Each has a `-fast` id (`spirula-geometry-base-fast`, ...): the same pack at
half size plus a refiner pack of 23-41 KB from the same release, about 2.5x
faster ("Fast mode" below). A fast id downloads both files.

Geometry packs output rays, normal, logd, sky, see_through and valid; masks
packs person, vehicle, animal, sky, water, glass, mirror, screen and valid.
Base is a ViT-B encoder and small a ViT-S, with the same decoder, so a size
costs the same in every release. v2026.12.27 trains its DPT heads from
scratch, on the synthetic data and labels v2026.12.25 was fine-tuned on
(see-through areas relabelled for splatting).

A pack's metadata names its task, size, the format version this reader accepts
(3) and its output channels; `ssnet::identify` reads only the table of
contents, so the GUI's file check never decodes weights.

## The network

`model/Network.cpp`. One shape for both, sized from the tensors:

- a ViT, patch 16, with a class token and four storage tokens, LayerScale, and
  split-half RoPE on the patch tokens only (the prefix is not rotated);
- a DPT neck tapping every quarter of the depth (projection, then x4 and x2
  transposed convs, identity and a stride-2 conv; per-level 3x3 convs; fusion
  from coarse to fine with residual conv units), ending at half resolution;
- an image branch at full and half resolution, fed RGB in [-1, 1] plus the
  pixel coordinates, merged with the neck through GroupNorm + GELU convs, and a
  1x1 head of logits at full resolution. Geometry adds a scale head on the
  normalized class token.

The input goes in at the longest side `Options::max_side` (1008), each side
rounded half-even to a multiple of 16, resized with the antialiased bilinear
filter torch and PIL use (`nn::resize_rgb_bilinear`); the logits come back at
the size asked for. `ssnet::prepare` is that resize and normalization alone,
with no device, so a caller makes the next frame's input while a pass runs
(`sam::Masker::prepare`, `app::GeometryModel::prepareInputs`); of 8-bit RGB it
resizes from the bytes, with no float copy of the frame. At load, the
transposed-conv weights are repacked for `nn::conv_transpose_patch`, and the
two convs that read a concatenation (`up_half.0`, `fine.0`) are split in two
and summed, so the concat never exists. `Network::planArena` mirrors every
allocation of a pass; `Predictor` reserves that plus a small margin and checks
it after the pass.

`Predictor::submit` / `submitGeometry` queue a pass and return; `forward` /
`geometry` of the `Pending` wait for it and read the head on any thread, so the
next pass runs while this one is read (the mask finish and geometry finishing
threads do). The device copies only the channels asked for, gathered and then
resized on the GPU, into a host-visible slot per pass in flight: masks read
the prompt's classes, geometry three to nine of its ten. The single queue runs
in order with a barrier after every command, so the next pass reuses the arena
without a second one. On 470 1920² fisheye frames (RTX 5070): fast masks 58 ->
32 ms a frame (GPU 58% -> 99%), fast geometry normals 42 -> 34 ms (74% -> 90%);
the full packs 8-14% faster. With `--depth` the run is bound by PNG encoding.

Two kernels of its own (`shaders/ssnet.slang`) follow the head. `submitMasks` /
`masks` run `mask_planes`: every pick's 0/255 plane at the output size in one
pass, so a class costs one byte a pixel to read back, not four, and the host
never sees a float map. `GeometryOptions::normal_bytes` runs `normal_bytes`:
the mask, the normal and the trainer's 8-bit encoding, three bytes a pixel.
`spirula geometry` asks for it when a frame is read as it is (a native fisheye)
and not turned; against the host encode, a level apart on ~3 values in a
million.

The 3x3 convs below 128 channels (the detail branch, the DPT's last levels, the
refiner) take `ConvOpts::direct`, one kernel with no column buffer: GPU time of
a 1008x1008 small fast geometry pass 26.0 -> 15.4 ms, im2col and GEMM's 17.5 ms
now 5.1 in the direct kernel and 1.9 in the wider convs. It sums
in another order: on the 470 frames below, normals differ in 0.001% of values
and masks in 5-11 pixels of 1.7 G.

With "person; border" and sky on 470 1920x1920 fisheye frames (RTX 5070),
fast masks went 61 -> 35 ms a frame with device thresholding, a faster margin
and two frames finishing at once (`app::mask_frames`), then to 22 (base) and
19 ms (small) with the direct convs, miniz PNGs and three finishing. Fast
geometry normals at 1008x1008 went 34 -> 21 (base) and 17 ms (small), the GPU
at 100%.

### Precision

Every block's attention runs P @ V in FP16 on tensor cores
(`AttnOpts::allow_fp16_pv`); softmax and QK^T stay FP32. Measured per block,
on five frames (garden, kitchen, office, two 960² fisheyes) with both packs:
block 0 accounts for nearly all of the change, the last six for about a third
of it, and with all twelve in FP16 the outputs sit within the FP16 GEMM
operands' own noise. Against FP32 P @ V: normals 0.008-0.022° mean (p99 under
0.09°), logd 1e-4 to 5e-4, sky/valid flips at most 0.003%, mask logits at most
0.0019 and flips at most 0.009%. Against the PyTorch reference, FP32 and FP16
P @ V land on the same numbers (normals 0.008-0.030° mean, mask logits
0.0025-0.0029). Attention fell from 1.83 to 0.75 ms a call.

GroupNorm statistics are reduced in chunks of rows (`nn::group_norm`): one
workgroup a group left the device idle, 1.5 ms a call at 960², now 46 µs.
What remains at 960², per pass: im2col 28 ms, FP32 GEMMs 28 ms (image-branch
convs whose K or N misses the tensor-core multiple of 16), attention 23 ms,
FP16 GEMMs 17 ms. FP16 im2col columns would be the next step.

`ssnet_test --profile` with `SS_PROFILE=1` prints the per-kernel table.

## Fast mode

A refiner pack (`@refiner half_<width>x<depth>_dpt<n>`) pairs with the base
pack of its task and size; `Predictor::load` of one resolves the base as its id
would, so a file chosen with `spirula weights` is used too. `@source_step`
records the base step it was trained on, but any step of that size loads.

The working frame (longest side 1008) is padded to even sides by repeating
the far edge, halved with the antialiased filter, and run through the whole
network. The refiner, in FP32, reads the full frame's 2x2 cells as 12
channels of `(rgb - 0.5) * 4`, the coarse head as guides (geometry: normals
less the forward axis, logd, mask logits x 0.1; masks: logits x 0.1) and a
1x1 projection of the head's 48 input channels, through 3x3 GELU convs on the
half grid. A 1x1 conv and PixelShuffle(2) (`nn::conv_transpose_patch` with a
per-tap bias) add its correction to the coarse head bilinearly doubled; rays
are never corrected. `Network::forwardHalf`, planned by `planHalfArena`.

| id | refiner | step | GPU ms at 1008x567 (RTX 5070), full / fast |
|---|---|---|---|
| `spirula-geometry-base-fast` | 24x2 | 25 500 | 124 / 49 |
| `spirula-geometry-small-fast` | 24x2 | 29 500 | 111 / 45 |
| `spirula-masks-base-fast` | 16x2 | 30 000 | 125 / 49 |
| `spirula-masks-small-fast` | 24x2 | 10 000 | 103 / 45 |

Times are a whole `Predictor` call, host resize included. Against the PyTorch
FP32 reference from the same input (779x520, 980x545, 1008x371, so
every crop path): per-channel mean relative error 4e-5 to 2.8e-3 and logit
signs agreeing on at least 99.987% of pixels, while the refiner itself moves
each channel 43-60 times that. On 65 real photos the refined heads were closer
to the full-size model than plain bilinear doubling (normals 13.76 against
13.97 degrees for base) and keep thin structures -- sky between branches,
window bars, glass edges -- that doubling loses; fine texture stays softer
than full size, and what the half-size pass misses outright (small distant
objects) stays missed. Below a 1008 side the network runs under the 504 it
was trained on.

## Geometry

`Predictor::geometry`: rays are `normalize(raw[0:3] + (0,0,1))`, normals
`normalize(raw[3:6] - (0,0,1))`, both in the OpenCV camera frame. Distance
along the ray is `exp(logd - median + log_scale)`, the median over pixels that
are neither sky nor invalid (sampled on a grid, about 65 536 pixels), and the
exponent clamped to [-10, 11]. The mask is `min(P(valid), 1 - P(sky))`; below 0.5 both maps
get the no-data sentinel. `see_through` is read by nothing yet.

The network predicts each pixel's ray, so it reads fisheye and distorted frames
as they are: `spirula geometry`, the GUI run and its preview plan those through
`GeometryWarp::planNative` (one face, the frame at output size). An
equirectangular frame becomes two opposite equidistant fisheyes of 200°, each
upright, sized to the panorama's angular density, and cross-faded over the 20°
band both see (`--check` realigns a 1.5x scale error on one face to 2e-4).
That is half the time of six cube faces (72 Tata panoramas at 1008x504: 7.3
against 15.1 s). In the band a face reads its own rim as outside the lens, so
there only the face nearer its centre may mark sky. `--split yes` still cuts
any frame into pinhole faces. `--ray-depth auto` writes ray depth for a native
frame exactly when the trainer reads one (`camhost::splits_to_pinhole_faces`);
z depth is the distance times the pixel's unit-ray z, from the calibrated camera.

`--max-size` defaults to 1008 for this model (1064 for the others): it was not
trained on larger sides. The GUI's Inference size follows the model picked
unless the user typed another.

## Masks

`sam::Masker` drives it (`MaskOptions::model` = the pack): each phrase names a
class -- `person`, `vehicle`, `animal`, `sky`, `water`, `glass`, `mirror`,
`screen`, or `border` for outside the lens (1 - valid) -- with a few synonyms
(people, car, window, monitor...). An unknown phrase is an error that lists the
classes. Each class is one detection, its pixels those whose logit clears
`logit(threshold)`; it then goes through the same margin, negative phrases and
polarity as SAM's matches, and `feature_text` classes become the 128 band.
Every frame is masked on its own: no clicks, no tracker, no memory bank.

The GUI offers no text for it: "What to remove" ticks person, vehicle, animal
and border (person and border by default), and Advanced ticks the five
reconstruction-only classes (`MaskSettings::classes`, `feature_classes`;
`as_classes()` is what a run and the preview get). A preset's SAM prompt is
left alone, so switching back to SAM restores it. The 360 camera dataset
preset masks with `spirula-masks-base` and leaves "Remove fixed areas" off,
the border class doing what the fitted lens circle did; only a panorama with a
lens switched off turns it back on, its black half known
(`dataset_adapt_preset`). Every other preset keeps SAM 2.1 and the circle.

## Testing

```bash
./build_vulkan/ssnet_test                                   # resize and ids; SKIP without a pack
./build_vulkan/ssnet_test --model geometry-base.sswp --model masks-small.sswp
./build_vulkan/ssnet_test --model geometry-base.sswp --refiner geometry-base-refiner.sswp
./build_vulkan/ssnet_test --model F [--refiner R] --dump DIR IMG...   # raw heads as .npy
SS_SSNET_DUMP=/tmp/ours ./build_vulkan/ssnet_test --model F --image IMG   # rgb, raw, scale
./build_vulkan/spirula geometry --check                     # includes native frames
```

Against the reference PyTorch forward in FP32 (TF32 off), from the dumped
input: per-channel mean relative error 1.6e-4 to 3.2e-3 at 389x260 and at most
9e-4 at 1008x653; sky and valid logits agree in sign on every pixel, the other
channels on at least 99.97%; `log_scale` within 6e-4 and the masked median
within 1e-4. The v2026.12.27 geometry and masks base and geometry small packs,
and v2026.12.25's geometry base, at 1008x653: mean relative error at most
3.2e-4 on every channel and `log_scale` within 2.4e-4.
