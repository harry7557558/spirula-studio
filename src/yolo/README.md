# Class-prompted instance masks, YOLO26 (`src/yolo/`)

Ultralytics YOLO26 instance segmentation on the inference layer (`src/nn/`):
an image in; one box, score, class and mask per instance out, asked for by
COCO class name. It is for the job where what to mask has a class name and
every frame can be answered alone: one forward pass, no prompt encoder.

`sam::Masker` drives it (`MaskOptions::model` = a YOLO id or an `.onnx` file,
`text` = class names), so `spirula sam segment` and `spirula sam track` reach
it as they reach the other models. Each instance becomes one detection and
goes through the same margin, union and polarity as a prompted object: the
named classes are removed unless `--keep-prompted`, and `--neg-text` names
classes to carve back out.

```bash
spirula sam track --model yolo26n-seg --text "person; car" --frames frames/ --out masks/
```

## Limits

- **Class names only.** `--text` takes COCO's 80 names (`Classes.h`). COCO has
  no class for a hand, a selfie stick or a shadow, so a mask ends where the
  model's `person` ends. Clicks and `--detector` are refused in
  `Masker::init`; `--feature-text` is ignored, as COCO has no sky.
- **Each frame alone.** Nothing is tracked or remembered across frames.
- **The score is the model's own.** `--threshold` is shared with the other
  models and stays 0.5; Ultralytics' predict default is 0.25, and each size
  scores the same object differently. Lower it for recall.
- **Tested on one machine**, an NVIDIA GPU under Windows.
- **The translations of the help line are machine-made** (`model_kinds` in
  `i18n/catalog/SamHelp.h`).
- **Command line only.** The GUI's model list does not offer these ids.

## Rules

- **Vulkan only**, like every model directory on `nn/`. Built with
  `SS_BUILD_SAM`.
- **Model-specific things live here, never in `nn/`.** The one general op it
  needed, padding on `nn::maxpool`, went into `nn/` and is tested there.
- **The checkpoint is Ultralytics' own ONNX export, parsed in process.**
  Nothing is converted: `nn/io/Onnx.cpp` reads the initializers and the graph
  is hard-coded in `model/Model.cpp`.
- **The weights are Ultralytics', which publishes them under AGPL-3.0.** Every
  id names the `yolo` licence family, so its download asks for consent like the
  other gated models (`app/ModelLicenses.h`). An id is fetched from
  Ultralytics' GitHub release only, never from the project's mirror; a file
  given by path is loaded as it is.
- **Where the graph came from.** `model/Model.cpp` was written by reading
  Ultralytics' `block.py` and `head.py` and corrected against the exported
  ONNX graph (below). `Classes.h` lists COCO's class names as dataset labels.

## Checkpoints

| id | file (release `v8.4.0` of `ultralytics/assets`) | bytes |
|---|---|---|
| `yolo26n-seg` | `yolo26n-seg.onnx` | 11,218,582 |
| `yolo26s-seg` | `yolo26s-seg.onnx` | 41,912,273 |
| `yolo26m-seg` | `yolo26m-seg.onnx` | 94,615,730 |
| `yolo26x-seg` | `yolo26x-seg.onnx` | 251,680,732 |

Exported by ultralytics 8.4.38 (n) and 8.4.41 (the rest) with `end2end=True`:
the one-to-one head only, BatchNorm fused into every conv, no DFL, no NMS.
Every width, block kind and repeat count is read off the file: from m up every
C3k2 holds C3k blocks, and x repeats each block twice. A YOLO11 export is
refused at load (its box branch is 64 wide, the DFL bins).

## Layout

```
Yolo.h                 the public surface: Predictor, DetectOptions, Detection
Classes.h              COCO's class names and the rule a name is matched by
Yolo.cpp               letterbox, host decode, device masks
model/Fetch.{h,cpp}    the id table: URL, SHA-256, size, the licence family
model/Weights.{h,cpp}  initializers -> device tensors, folded (below)
model/Model.{h,cpp}    the forward pass
tests/yolo_test.cpp    checkpoint gate, timing, the raw dump the parity script reads
```

## The graph on the op layer

Feature maps are channel-last, so a 1x1 conv is `nn::linear` and a 3x3 is
`nn::conv2d`. Nothing in the network depends on the grid size, so the canvas
is the image scaled to the longest side (`img_size`, 640 by default) and padded
right and bottom to multiples of 32 -- a 2:1 panorama runs at 640x320, not
640x640.

**No concat and no split exist on the device.** Every concat in this network is
consumed by a 1x1 conv and every split is produced by one, so at load
`Weights.cpp` cuts the matrices instead: a conv over `[x0 | x1 | x2]` becomes
one GEMM per block accumulating through the epilogue's residual, and a conv
whose output is halved becomes two GEMMs writing each half where it is read.
That covers `C3k2.cv1` / `cv2`, `C3k.cv3`, `SPPF.cv2`, `C2PSA.cv1` / `cv2` and
the four head concats.

## Conventions that are not guessable

Each was settled by the exported graph, not by the module source as first read.

1. **SPPF's first conv has no activation, and the block adds its input back.**
   YOLO26 rows pass four arguments to `SPPF` and `parse_model` only restores
   the SiLU for the older three-argument rows; the graph shows `Conv -> MaxPool`
   with nothing between, and an `Add` of `model.8`'s output after `cv2`.
2. **Layer 22 is not a C3k.** `C3k2 [1024, True, 0.5, True]` sets `attn=True`,
   and its inner module is a `Bottleneck` followed by a `PSABlock` -- the
   initializers are `m.0.0.*` and `m.0.1.attn.*`.
3. **Proto26 sums three levels.** P4 and P5 each go through a 1x1 and a
   nearest upsample (x2, x4) and are *added* to P3, then `feat_fuse` and the
   usual Proto. Its training-time semantic branch is not in the export.
4. **The attention's q and k are 32 wide and v is 64.** `nn::attention` takes
   one `head_dim`, so the qkv matrix is re-laid out at load as
   `[q heads | k heads | v heads]` with q and k zero-padded to 64 rows: a zero
   row changes no dot product, and the scale stays `32^-0.5`.
5. **The box branch emits distances, not bins.** Four channels, left / top /
   right / bottom in grid units from the cell centre `(x + 0.5, y + 0.5)`,
   times the level's stride. The anchor and stride constants in the file are
   not read.

## Decode and masks

The device copies out the requested classes' logit columns, and the host
downloads those and the boxes (`[A, 4]` and `[A, k]`, 168 KB at 640² for one
class, against 3.9 MB for every head buffer), keeps every anchor whose best
requested class clears the threshold -- compared as logits, so the sigmoid
runs on survivors only -- and sorts by score. The one-to-one head is trained to
emit one box per object, so there is no NMS; `DetectOptions::max_det` caps the
count.

Masks: the survivors' coefficients are gathered on the device as `[n, 32]`,
one `matmul_nt` against the prototypes gives `[n, hp * wp]` logits, and
`resize_binarize` writes each row as packed bytes at the canvas size mapped to
the image, thresholded at logit 0 (Ultralytics' `gt_(0.0)`). Only the box's
rows come down, and the host crops them to the image and the box.
Ultralytics crops at prototype resolution before upsampling; cropping after is
a boundary-pixel difference the masking margin swallows.

## Testing

```bash
./build_vulkan/yolo_test                                   # cached checkpoints, synthetic canvas, or SKIP
./build_vulkan/yolo_test --model yolo26n-seg --image IMG --text person --out mask.png --repeat 3
python3 tools/yolo/compare_ort.py --onnx yolo26n-seg.onnx --image IMG --dir DIR \
    --test build_vulkan/yolo_test [--stages] [--fast]
```

With no arguments `yolo_test` runs every cached checkpoint through a synthetic
canvas with only `Model::planArena` reserved, so a size the plan undercounts
fails there; with none cached it skips, since the weights cannot be embedded.

The parity script exposes the graph's own pre-selection tensor as an output, so
the comparison is over every anchor rather than the 300 the export keeps, and
`--stages` compares each layer's output to bisect a mismatch.

Measured on `yolo26n-seg` over a 640x640 letterbox of Ultralytics' bus street
scene, all 8400 anchors, RTX 4060 Ti:

| | f32 weights, `SS_NN_COOPMAT=0` | as shipped (f16, tensor cores) |
|---|---|---|
| boxes, max px | 9.5e-4 | 1.05 |
| class probabilities, max | 8.3e-6 | 3.1e-2 |
| mask coefficients, rel L2 | 1.0e-6 | 1.2e-3 |
| prototypes, rel L2 | 1.6e-6 | 1.8e-3 |
| the export's top-300 class ids | identical | identical |

In the first column every layer's output agrees to a relative L2 between 2e-7
and 2e-6: fp32 accumulation order and nothing else. The second column is the
tensor-core path's fp16 operands, the same size of effect `src/moge/README.md`
and `src/birefnet/README.md` report; neither is a quality knob. m and x were
compared the same way in f32 (every layer within a relative L2 of 2.4e-6, class
probabilities within 1.4e-6).
