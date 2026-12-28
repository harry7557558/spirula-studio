# Native InstantGS core

Derived from [InstantGS](https://github.com/jonggul2/InstantGS/tree/e2a14b9df502f1dc5222d28f2b1e26707de389a2)
by Jongyoon Kim and Jungdam Won, revision `e2a14b9df502f1dc5222d28f2b1e26707de389a2`.
The upstream [Apache 2.0 license](LICENSE) accompanies the sources.

Spirula Studio uses the CUDA implementation of initialization, sorting,
rasterization, optimization and densification. The native port replaces
ATen storage with CUDA buffers. `Spirula.cpp` adapts a single step to
[`Instant.h`](../../backend/api/Instant.h). The host application owns the
training loop, image losses, data, evaluation and exports.

`Interop.cu` handles image and parameter conversions. `RayChannels.cu`
blends RGB, transmittance and optional range in a single tile traversal.
The backward pass accumulates color and geometry gradients together.
RGB-only draws keep the original bucket renderer. Set
`SS_INSTANTGS_FUSED_RAYS=0` to run the separate ray passes for comparison.
Both backward paths can accumulate detail statistics from the color
weights. Set `SS_INSTANTGS_REFERENCE_DETAIL=1` for the separate traversal.
The Adam kernel evaluates the shared per-splat regularizers.
`Regularization.cu` sets initial shapes and `Prune.cu` enforces the splat cap.

The first-stage kernel in `training/loss.cu` adapts the upstream strip SSIM kernel to
interleaved Spirula appearance buffers and adds metric reductions.
The default switches to blur-tolerant SSIM after 70% of steps.
The adapter also schedules
per-camera tile order and structure maps, and decodes a full model
snapshot only when a consumer requires one.

See [training options and checks](../../../docs/notes/instantgs.md).
