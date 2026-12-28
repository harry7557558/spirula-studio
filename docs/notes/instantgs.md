# InstantGS training

Choose **Training strategy** in the basic training options. Standard remains
the default. InstantGS defaults to 1,000 steps.
An explicit step count rescales the schedule. The strategy controls
initialization, batch and resolution stages, SH activation, rasterization,
geometry and color Adam, pruning and splitting. Loss settings still belong to Spirula
Studio. The [native adapter](../../src/external/instantgs/README.md) runs
inside the shared training loop.

## Requirements and commands

Build with Linux, CUDA 12.8 or newer and SM 80 or newer for every
target architecture. The CUDA build enables the adapter by default on
supported targets. Set `-DSS_BUILD_INSTANTGS=OFF` to omit it.

```sh
bash build_develop.bash -DSS_BACKEND=cuda -DSS_BUILD_INSTANTGS=ON
build_cuda/spirula train 3dgs --data "$DATA" --training-strategy instantgs \
  --keep-viewer-alive 0
```

Use 3DGS, SH degree 0 to 3, no SB lobes, preallocated splat tensors and
the Standard split-batch option off. Use Standard for ROI or checkpoint
resume. Saved snapshots do not contain InstantGS optimizer state.

Start from at least four seed points or use `--init-ply` with a trained
Gaussian PLY or a run directory in the dataset's coordinate frame. This
starts a new optimizer. The import keeps the highest-opacity splats up to
`--cap-max` and applies the configured world size limit. Higher SH bands use
InstantGS block quantization. Set the training SH degree to match the file.
Extra bands are dropped and missing ones start at zero. By default all
configured bands are active immediately for a PLY start. Use
`--init-ply-add-points 1` to fill remaining capacity with dataset seeds.

## Cameras and INSV

InstantGS trains on undistorted pinhole images and native equidistant
fisheye images. Leave **Split fisheye into perspective views** off
(`--warp-to-pinhole 0`) to keep one camera per input. Check this setting
in saved configurations and the 360-camera preset, which can enable splitting.

For dual-lens INSV captures, open the prepared dataset with the two
image streams, their COLMAP calibration and masks. Each lens keeps its
own pose, intrinsics and valid image region. RGB, masks and optional
geometry targets stay in the original camera frame. Choose **native** and
leave **Progressive resolution** at its default to finish at the original
size. In the CLI, omit `--progressive-resolution` and
`--max-train-batch-size` to use the strategy defaults.

The CUDA path uses the same generated 3DGS projection and derivatives
as Standard. The radial, tangential and thin-prism terms use the internal
ThinPrism order, with absent terms set to zero. A fourth root converts
the fisheye sort key to distance units before packing. Densification
projects probe positions and all three axes through the lens Jacobian.
InstantGS still handles tile binning, blending, statistics and optimization.

To reproduce a split run, use `--warp-to-pinhole 1`. Wide equisolid
lenses still select splitting automatically. The uniform faces of one
camera must fit one warp pass (at most eight views and 16,777,216
combined pixels). Evaluation uses the original camera unless
`--eval-on-faces 1` is requested.

## Schedule and color

The default progressive schedule starts at quarter resolution and reaches
half and full resolution at 40% and 60% of the run. At 4,000 steps or
more, those milestones move to 20% and 35%. Small images can skip a
stage. For long runs on native fisheye images with a short side of at
least 3,072 pixels, the planner can add a one-third stage and delay
full resolution to leave at least 2,000 full-size updates and eight
nominal passes. Explicit resolution settings take precedence.

Point-cloud starts activate higher SH bands at 15%, 35% and 55%,
up to the configured degree. With `--sh-degree 0`, the model stores
and optimizes only the base color. Use Standard for SH degree 4.

## Multi-view training

Native pinhole and fisheye updates use the epoch estimate up to 32 views
and respect a smaller explicit batch limit. With 11,622 training cameras
and 800 batches per epoch, a full update uses 15 views. A group ending
early uses its actual number of cameras.

The planner reserves space for model state, image buffers and any gradient
accumulation before budgeting four bytes per view and splat for projection
indices. The map can use up to 256 MiB, with a conservative 32 MiB budget
if free VRAM is unknown. Planning uses the larger of the initial count and
the splat cap. Each pass runs one to eight views. Set
`SS_INSTANTGS_PASS_LIMIT=1` through `8` to lower the per-pass limit.

Automatic batching reduces the estimate by one when a single camera
would otherwise need an extra pass. With eight views per pass, 17 becomes
16 and 25 becomes 24. An estimate of 15 stays at 15. The sampler still
includes the last partial batch of each camera group. At a fixed step
count, a smaller batch processes fewer views over the run.
A positive `--train-batch-size` or `--max-train-batch-size`, a non-default
`--batch-reference` or `--batch-exponent`, positive `--min-renders-per-refine` or
`SS_INSTANTGS_FIXED_COVERAGE=1` preserves the unaligned coverage estimate.
The opt-in adaptive stages keep their own schedule.

The general CUDA loss normalizes each InstantGS view independently so
a larger valid mask does not give that view more weight in a joint draw.
Each pass reads its own previous metrics. PSNR aggregates in MSE space.
A single pass needs no world gradient buffer. Smaller passes contribute
gradients weighted by their share of the effective batch. The first pass
stores world gradients in FP32. The final pass merges them with its own
gradients and applies regularization, PCA and Adam once.
Intermediate passes skip stored gradients for untouched splats.
The closest contributing view sets the screen limit. All views contribute
to the split statistics and detail map, with at most one support vote
per splat per optimizer step. Densification and pruning follow that update.

Set `SS_INSTANTGS_ADAPTIVE_BATCH=1` to try smaller batches in later
stages. This can reduce camera coverage between refinement steps.

## Rendering and losses

The renderer packs visible projection records and reuses scratch space
for sorting and backward propagation. A pass that overflows its buffers
retries before evaluating the loss. Depth-supervised draws can blend
color, transmittance and range together. For heavily populated tiles,
warps process segments in parallel and combine them in depth order.
Set `SS_INSTANTGS_FUSED_RAYS=0` to compare with separate passes.

Image losses, masks, depth and normal targets use the shared training
pipeline. The short-window SSIM path switches to blur-tolerant SSIM at
70% of training. Evaluation and exports decode the current model on demand.
During refinement, the allocator keeps probe statistics in VRAM when
the [memory budget](train-forecast.md#vram) allows. For comparison,
`SS_INSTANTGS_DEVICE_PROBES=1` forces device storage and
`SS_INSTANTGS_DEVICE_PROBES=0` prefers mapped host storage for large planes.

## Checks

```sh
cmake --build build_cuda --target train_config_test progressive_resolution_test \
  instant_image_test instant_tiles_test instant_ray_channels_test
build_cuda/train_config_test
build_cuda/progressive_resolution_test
build_cuda/instant_image_test
build_cuda/instant_tiles_test
build_cuda/instant_ray_channels_test
SS_INSTANTGS_PACKED=1 build_cuda/instant_ray_channels_test
SS_INSTANTGS_FUSED_RAYS=0 build_cuda/instant_ray_channels_test
```
