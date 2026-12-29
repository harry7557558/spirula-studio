# GPU inference (`src/nn/`)

A general-purpose inference layer on Vulkan + Slang: its own Vulkan runtime
(`nn/vk/`), a device tensor, an op set, and host image I/O. **It knows nothing
about any model** — `src/sam/` is the first thing built on it, and if a feature
detector, a matcher or a depth model is added later it builds on this
unchanged. Do not put model-specific constants here.

Vulkan-only, like `src/sfm/`: built by default for `SS_BACKEND=vulkan`
(`SS_BUILD_SAM`) and absent from a CUDA build. It keeps its own Vulkan context
and resolves the same native selector identity as the other built-in Vulkan
workflows; physical or logical device handles are never shared.

Runtime knobs: `SS_NN_LOG=0..3`, `SS_VK_DEVICE=<index|name|auto|uuid:hex>`,
`SS_PROFILE=1`, `SS_VK_VALIDATION=1`, `SS_NN_DEBUG_SYNC=1`, `SS_NN_COOPMAT=0`,
`SS_NN_COOPMAT2=0`, `SS_NN_GEMM_FAST=0`, `SS_NN_FP16=0`, `SS_SUBMIT_BUDGET_MS`, `SS_VK_SUBMIT_LOG` (docs/notes/gpu-submit-budget.md),
`SS_NN_METAL=0|1` (macOS, below).

Host loops in `core/Parallel.h` accept a process-local thread cap through
`nn::set_parallel_threads(unsigned)`, including the calling thread.
`nn::parallel_threads()` returns the effective cap, limited to hardware concurrency
with a minimum of one. Zero restores the default automatic hardware sizing.
The setting is atomic; each `parallel_for` snapshots it once, so changes do not
resize an in-flight loop. It is a per-loop cap, not a shared pool across concurrent
or nested calls. Worker processes set it before starting their host work.
`nn::configured_parallel_threads()` returns the configured value, retaining zero
for automatic sizing. `nn::load_image` forwards an explicit cap to EXR/TIFF
decoders, but preserves their all-core default when no cap is configured.

The context probes optional `VK_EXT_memory_budget`. `Context::memoryBudget`
queries the selected device's current local-heap budgets and usage, or returns
an empty report when unsupported. The query in `core/VulkanMemoryBudget.h`
is shared with the trainer's memory reporting. `Allocator` exposes live bytes
and allocation count so model-owned caches can adapt to device headroom and
`maxMemoryAllocationCount` without a fixed cache size or device-name rule.

## The op layer

An op runs when you call it, writing into a caller-provided output — usually an
`Arena` tensor inside an `ArenaScope`. There is no computation graph, and that
is deliberate: a module's forward pass reads as straight-line C++ next to its
PyTorch reference, and the arena's scoping is the whole memory strategy.

`Blocks.h` holds the few composites more than one model is built from (the
LightGlue-family message FFN). They take their weights as arguments, like an op.

### FP16 Activation Tier

Models opt in by allocating selected activations as `DType::F16` when
`fp16_activations_enabled()` is true. The tier requires Vulkan cooperative
matrices, FP16 arithmetic and 16-bit buffer storage. GEMM and attention
accumulation, split-K partials, LayerNorm reductions, and RoPE math use FP32.
Set `SS_NN_FP16=0` for an FP32 activation run on the same binary, or use
`set_fp16_activations_enabled()` for in-process A/B tests.

### Layout conventions

Shapes are **PyTorch order** (row-major, slowest dim first). ggml's reversed
`ne[]` is undone once, in the weight loader.

| | |
|---|---|
| feature maps | `[H, W, C]` — channel-last. LayerNorm2d becomes LayerNorm; a 1×1 conv becomes a Linear. |
| token sequences | `[N, n_heads * head_dim]` — a fused qkv projection lands exactly where the attention kernel indexes, with no permute. |
| weights | `[out_features, in_features]`, the checkpoint's bytes unchanged. A `[Cout, Cin, kh, kw]` conv kernel is the same memory as the `[Cout, Cin*kh*kw]` matrix, and `Tensor::asMatrix()` is how ops see it. |

## What is fused, and why

Fusion here is not micro-optimization: at these shapes the extra pass costs
more than the arithmetic.

- **GEMM epilogue** — bias, activation and a residual add. SAM 3's forward pass
  is ~200 Linears and most are followed by all three. The residual may alias
  the output (one thread per element), so `x = W·h + b + x` is in place.
- **LayerNorm + residual** — the post-norm blocks are always
  `x = LN(x + sublayer(x))`.
- **Attention** — flash-style, online softmax. Not optional: the ViT's global
  blocks are 5184 × 5184 × 16 heads, 1.7 GiB of scores.
- **Resize + threshold + byte pack** — mask export, so the host never sees a
  float mask.

## Kernel selection notes

- **GEMM** kernel selection lives in `OpGemm.cpp`:

  | when | kernel | tile |
  |---|---|---|
  | wide cooperative GEMM, 32 KiB shared memory, dense input, `K` ≡ 0 mod 16 | `gemm_nt_coop_fast` | same output tile as `gemm_nt_coop`, `BK`=16 |
  | cooperative matrix, 16-byte aligned fp16 weight, `M,N ≥ 128`, `N,K` ≡ 0 mod 16 | `gemm_nt_coop` | 128×128 on wave32, 64×128 on wave64 |
  | cooperative matrix, 16-byte aligned fp16 weight, `16 ≤ M < 128`, `N ≥ 128`, `N,K` ≡ 0 mod 16 | `gemm_nt_coop_small_m` | 16×64 |
  | `M ≤ 4` | `gemm_nt_thin` | one workgroup per output element, reduce over K in registers |
  | `M ≥ 128`, `N ≥ 128`, fp16 weight | `gemm_nt_big` | 128×128, `BK`=16, 8×8 accumulators per thread |
  | otherwise | `gemm_nt` | 64×64, `BK`=16, 4×4 accumulators |

  The cooperative kernels use FP16 operands and FP32 accumulation. The
  16-row tile covers text and prompt projections and zero-pads partial rows.
  The thin kernel covers single-token projections and mask heads.
  `gemm_nt_big` stages FP16 weights in shared memory.

  The Tiered Fast Path uses vector loads for weights and 16-byte-aligned
  activation rows. It double-buffers both operands in 24 KiB of shared memory.
  One workgroup barrier publishes each 16-column K tile. The 8 KiB epilogue
  uses subgroup barriers. `nn_ops_test --bench`
  reports `coop` and `coop-fast` side by side on eligible shapes. Set
  `SS_NN_GEMM_FAST=0` to use the Baseline Vulkan Path.

  `sparse_conv` uses the baseline kernels with `x` read through a neighbour
  table (`kGatherCi` in `gemm` and `gemm_coop`): row m, column t·Ci + c is
  `x[nbr[m, t], c]`. It is a sparse convolution with no column matrix, which
  for MoGe-3's refiner would be 3.2 GB a convolution. Row splits move the
  table, not `x`. The gathered loads, not the multiply, bound it at narrow
  widths: at 32 output channels the tensor-core kernel is only 10% faster.

- **Attention** uses 16×16×16 cooperative matrices for head dimensions
  divisible by 16. The Baseline Vulkan Path (`flash_attn_coop`) computes
  `Q @ K^T` on tensor cores and uses scalar FP32 for `P @ V`. The Tiered Fast
  Path (`flash_attn_coop2`) also uses tensor cores for `P @ V`, staging V once
  per key tile and applying online softmax rescaling and final normalization
  to the FP32 output fragments with `MapElement`. Both P and V enter the
  matmul in FP16.

  Callers opt in through `AttnOpts::allow_fp16_pv` after checking model
  outputs. The default preserves FP32 probabilities and values for `P @ V`.
  SAM, MoGe-2, Metric3D, Grounding DINO and BiRefNet opt in.
  MoGe-3 opts in when sparse depth refinement is skipped. RoMa v2 keeps FP32
  `P @ V` to preserve dense correspondences on ambiguous patches. LightGlue and
  LoMa-B128 opt in for the final two layers of their nine-layer matchers, where
  the rounding has less effect on assignment scores. FlexGlue opts in for its
  final layer, after all early-stop checks.

  The tier requires `VK_NV_cooperative_matrix2` per-element operations,
  32-lane full subgroups with quad operations, and at least 32 KiB of compute
  shared memory. Set `SS_NN_COOPMAT2=0` to disable it for all callers.
  `SS_NN_FP16` controls activation storage independently.
  `nn_ops_test --bench` compares `coop` and `coop2` on supported devices.

  The scalar kernel is one 64-query × 32-key tile whatever the head dim: Q and K are
  staged in 16-dim chunks, so shared memory no longer scales with `head_dim`
  and the per-thread work is a 4×2 register tile of scores plus
  `4 × ceil(head_dim/16)` output accumulators. Any head dim up to 256 works; one
  that does not divide 16 (Hiera runs 96 and 72) just leaves lanes idle in the
  last chunk, and the bounds tests fold away for the aligned case because
  `kHeadDim` is a specialization constant.

  When `AttnOpts::arena` is set and the problem produces too few workgroups to
  cover the device, the launcher splits the key range across extra workgroups
  and merges the partial softmaxes in a second pass — see below for why that is
  the lever this kernel responds to.

## What the kernels are actually bound by

Measured with `nn_ops_test --bench`, which runs the attention kernels at the shapes SAM 3
uses. The fp32 analysis below is from an RTX 3070 Laptop; the cooperative-matrix
numbers are from an RTX 5070 Laptop, where the fp32 kernels land at 7.2–8.4
TFLOP/s. Worth reading before tuning either of them, because the two are bound
by different things and the obvious lever only works on one.

An Ampere SM retires 128 fp32 FMAs and reads 128 bytes of shared per clock, so
a kernel gets **one shared byte per FMA** and no more. `gemm_nt_big` is exactly
where that predicts: 4×4 accumulators spend 2 bytes/FMA and ran at 3.5 TFLOP/s;
8×8 with an fp32 weight tile spends 1.0 and ran at 4.7; 8×8 with the weight
tile kept fp16 spends 0.75 and runs at 5.3–6.4. Each step tracked the ratio.

`flash_attn` does not behave that way. Cutting its shared traffic per FMA by
1.7× (a 64-key tile with 4×4 score registers and fp16 probabilities) measured
*identical* — 2.99 vs 2.93 TFLOP/s on the ViT window shape. It is bound by
latency and occupancy, and the lever that moves it is more workgroups: the same
kernel over 5184 queries runs at 3.2 TFLOP/s with 16 heads to spread across and
2.0 with one head (81 workgroups on 46 SMs).

That prediction held, and **flash-decoding** is now implemented on the strength
of it. One head over a few thousand queries is the memory attention's shape and
nobody else's, so the launcher splits the key range only when the workgroup
count falls below `kTargetBlocks`:

| shape | single-pass | split-K |
|---|---|---|
| 5184 q × 5184 k, 1 head, d256 | 1.64 TFLOP/s | 2.36 |
| 4096 q × 28 672 k, 1 head, d256 (SAM 2 memory cross) | 2.02 | 2.60 |

which is what a tail-efficiency model predicts: 64 workgroups over 46 SMs is
1.4 waves at ~72% occupancy, and splitting eight ways takes it to 11 waves at
96%. Raising the target past 512 measured flat, so the win is the tail and
nothing else — 2.6 TFLOP/s is this kernel's steady-state rate. Going further
means fp16 operands and cooperative matrix, which is outside the Vulkan 1.2 core
baseline.

The combine pass costs one extra kernel (~0.4% of frame time) and a partial
buffer of `n_splits × nq × dim` floats, taken from the caller's arena, which is
why `AttnOpts` carries an `arena` at all.

Register prefetching and an L2-friendlier grid order were both tried on the
GEMM and both measured flat; they are still in `gemm_nt_big` because they cost
nothing, but do not expect them to buy anything either.

### Cooperative matrix

`VK_KHR_cooperative_matrix` was what both of the above ran out of road against,
and it is now implemented in `gemm_coop.slang` and `attention_coop.slang`. What
the measurements said, in the order they were taken, because two of the four
steps went the wrong way:

| | fp32 | coop |
|---|---|---|
| the multiplies alone, operands already in shared | — | **45 TFLOP/s** |
| first working GEMM: both operands staged through shared | 8.3 | 7.7 |
| ... with the next K block prefetched into registers | 8.3 | 8.3 |
| ... reading W straight out of the weight matrix | 8.3 | **17.0** |
| a 128×256 tile (16 accumulator fragments per subgroup) | 8.3 | 9.5 |
| the same tile over 512 threads instead | 8.3 | 13.4 |

The lesson is in rows two and four. Tensor cores are ~5× the fp32 pipe here, so
a staging path that was free next to slow arithmetic is the entire cost next to
fast arithmetic — the first version did the multiplies 5× quicker and finished
no sooner. What removed it was noticing that the weight is *already* the operand
the hardware wants: `W[N, K]` read column-major with stride K is exactly the
`K × N` fragment, in exactly the fp16 the checkpoint holds, so W never touches
shared memory at all. Only `x` needs a round trip, and only because it is fp32.

Rows five and six are the usual answer to a memory-bound tile (make it bigger)
failing: 16 accumulator fragments is 128 registers a thread before anything else
is live, and it spills.

The attention kernel takes the same treatment for `Q @ K^T` only, and gains
less — 2.6 → 4.4 TFLOP/s on the ViT window shape, 3.1 → 3.3 on SAM 2's memory
cross-attention with split-K. The other matmul cannot move; the module comment
in `attention_coop.slang` says why.

End to end on that laptop: SAM 3 image segmentation 168 → 123 ms, SAM 2.1 Large
tracking 647 → 470 ms/frame, SAM 2.1 Tiny 299 → 246. On an RTX 3070 Laptop
(Ampere) the same kernels gain less — the GEMM 5.5–7.2 → 6.2–9.8 TFLOP/s and
attention 1.7–3.3 → 2.0–4.2 — and Tiny tracking goes 418 → 358 ms/frame. Two
generations, 1.17x and 1.22x on the same workload, so treat the Blackwell GEMM
row as the ceiling rather than the expectation.

Masks are effectively unchanged — 3 pixels in 13 M for a twelve-frame SAM 2.1
Tiny track, 38 in 17 M for a SAM 3 image, all on boundaries. Both kernels take
fp16 operands with an fp32 accumulator, which is the arithmetic PyTorch runs
these models in; `nn_ops_test` checks each path against a reference rounded the
same way, so the tolerances stay tight rather than being widened to absorb it.
- **Quantized weights** are a storage format, not a GEMM. `dequant_nf4`
  expands bitsandbytes' NF4 (blocksize 64, bf16 scales, `dequantize_4bit`'s
  bf16 rounding) into the fp16 matrix the GEMMs above already take, optionally
  adding a merged LoRA product and scaling rows by a gate. It needs no device
  feature past the baseline, so a model that streams 4-bit weights runs
  wherever fp16 weights do; `src/marigold/` expands one projection at a time
  into a reused scratch. `LinearOpts::x_scale` is its companion: activations
  past fp16's range (Qwen-Image's reach 5e4) are prescaled by a power of two
  before the tensor-core kernel rounds them, which changes nothing else.
- **Convolution** is chunked im2col + GEMM, not a bespoke kernel. A full im2col
  of the seg head's 288×288×256 3×3 conv would be 764 MiB, so the output
  positions are chunked to keep the column buffer near 32 MiB. Depthwise is
  direct; transposed 2×2/stride-2 is a GEMM plus a scatter (the four kernel taps
  are four output-channel groups). One well-tuned matmul therefore carries ~95%
  of the model's FLOPs. The exception is opt-in: `ConvOpts::direct` runs a 3×3,
  stride-1 conv to fewer than 128 channels as one kernel, since below the
  tensor-core GEMM's width the column buffer cost more than the matmul (Spirula's
  1008×1008 heads: 17.5 -> 7 ms a pass). It sums in another order, so a model
  turns it on after its own parity check.

## The Metal path (macOS)

On Apple GPUs the SPIR-V kernels, translated by MoltenVK, use a fraction of the
ALUs. `OpMetal.mm` therefore runs attention and the large GEMMs on MPSGraph.
It is built on macOS (`-DSS_NN_METAL=ON`, the default there) and runs unless
`SS_NN_METAL=0`, on any device that passes `nn/vk/MetalInterop.mm`'s probe.
The probe requires macOS 15 for SDPA and offset `MPSNDArray`s, so macOS 13
and 14 run the Vulkan kernels.
Every other op, and every other platform, runs the Vulkan kernels unchanged.

- **Which ops.** `attention` with no bias, packed rows and a head dim of 16,
  32, 64 or 128, at any batch. `linear` and `matmul_nt` with fp32 activations,
  an fp32 or fp16 weight, an output of at least 128 x 128, and no neighbour
  gather. GEMM executables leave M dynamic, so a row count that follows the
  input (keypoints, chunk tails) does not compile a graph per call. The
  executables live in an LRU of 128.
- **Memory.** Every allocation is made exportable
  (`VkExportMetalObjectCreateInfoEXT`). A tensor becomes a 1-D `MPSNDArray` over
  its allocation's `MTLBuffer`, at its byte offset. Each wrap checks that the
  range lies inside the allocation and the buffer. It also checks that the
  buffer's GPU address equals the Vulkan device address, which is what proves
  the two objects alias.
- **Ordering, with no host stall.** Consecutive Metal ops share one command
  buffer on a queue of our own (a section). Opening one flushes the stream and
  waits on its timeline's `MTLSharedEvent`. Closing it signals the next value,
  and the next Vulkan submission waits on that. `Stream` closes an open section
  before it records again or syncs. A failed command buffer aborts the process,
  because it never signals and Vulkan would wait forever. So does a section
  that MPSGraph moves to a second command buffer, which nothing would order.
- **In place.** MPSGraph does not say whether a result may alias an input. An
  in-place op (`x = W h + b + x`) writes a graph-owned result and copies it out.
- **fp16 tier.** `nn::Fp16Scope` makes the Metal path cast operands to fp16,
  which the M5's GPU neural accelerators run, and honours `LinearOpts::x_scale`
  as the tensor-core kernels do. It fails fp32 parity bars by design, so a model
  opts in with its own flag and its own bars. Nothing in `nn` sets it.
- **Lifetime.** `nn::shutdown()` releases the compiled graphs once the stream
  is idle. The graph cache and the interop state are never destroyed at exit.
  MPSGraph's own statics can be gone by then, and releasing an executable
  after them aborts the process (seen on macOS 27).
- **MPS bugs it avoids** (macOS 26.6). SDPA aborts the process at head dim 96,
  is wrong at head dim 256, and aborts when the whole problem is one score
  (batch x heads x queries x keys = 1). Those shapes stay on Vulkan.
  `nn_ops_test --probe-attn B,nq,nk,H,D` runs one shape in its own process, to
  check a new OS.
- **Not covered.** `SS_PROFILE` times Vulkan dispatches only. Metal work shows
  up as the gap between them.

Measured on an Apple M5 Pro, macOS 26.6, MoltenVK 1.4.2:

| workload | Vulkan | Metal fp32 | Metal fp16 |
|---|---|---|---|
| attention 4096 x 4096, 8 heads, d64 (`nn_ops_test --bench`) | 18.6 ms | 5.75 ms | 1.65 ms |
| attention 5184 x 5184, 16 heads, d64 (SAM 3 ViT global) | 57.7 ms | 16.2 ms | 4.8 ms |
| GEMM 4096 x 1024 x 1024, fp32 weight | 2.86 ms | 1.47 ms | 0.58 ms |
| GEMM 5184 x 4736 x 1024 (SAM 3 ViT MLP) | 15.6 ms | 8.1 ms | 2.7 ms |
| MoGe-2 ViT-L, 1800 tokens (`moge_test --repeat 5`) | 810-813 ms (a second run: 1296-1318) | 662-670 ms | |

MoGe's stages agree with the Vulkan path to 3.2e-6 relative L2 or better.
LoMa's descriptors agree to 2.0e-6, with identical keypoints and match counts.

`nn_ops_test` reruns its suite with the Metal path on. It adds cases for
hand-off ordering in both directions, aliasing, unaligned offsets, the range
check, the smallest shapes and the fp16 tier. `nn_ops_test --bench` prints both
paths side by side.

## Portability rules for new kernels

These are load-bearing; see `src/nn/vk/README.md` for the device baseline.

1. Workgroup **X** must be a multiple of every plausible subgroup size. 2-D
   kernels use flat 64/128/256-wide X and decode `(x, y)` in-shader.
2. The Baseline Vulkan Path has a **16 KiB** shared-memory budget, the Vulkan
   floor. The wide and small cooperative GEMMs use 14.0 and 4.75 KiB.
   Cooperative attention uses 15.3 KiB. The separate fast GEMM module uses
   32 KiB and loads lazily after a 32 KiB runtime probe.
3. Never leave a params pointer field null if a shader may load through it —
   CPU Vulkan implementations speculate loads across branches. Use
   `vk::or_fallback()`.
4. No 8-bit or 64-bit integer types, and no `f16tof32`.
5. Grids cap at 65535 per dimension. Long flat ranges fold across `y`
   (`Stream::fold1D` + `fold_index`); a kernel that keeps out-of-range threads
   alive for a groupshared reduction must gate its block-indexed writes,
   because the last folded row is padding. GEMM's row tiles hit the same cap at
   4.2 M rows — a full-resolution 1x1 conv over a 2048x2048 map — and split
   into several dispatches on shifted pointers rather than folding.
6. Baseline reductions use a deterministic groupshared tree, not wave
   intrinsics, so wave32 and wave64 devices agree bit for bit. The wave32-gated
   `attention_coop2` Tiered Fast Path uses fixed-width 4-lane quad shuffles for
   online softmax within each row.
7. A kernel indexes from its params pointers with a 32-bit element index and
   the driver folds the byte offset to 32 bits, so an access 4 GiB past a
   pointer wraps back to it — silently, and widening the shader's index to 64
   bits does not change it. Only 64-bit pointer arithmetic does. A launcher
   handles this one of three ways:

   - **split**, onto shifted pointers (`span_rows()`): the elementwise and
     row-wise ops, `strided_copy`, and GEMM's row tiles. Costs nothing.
   - **widen**, via `span_entry()`, which swaps `misc.foo` for
     `misc_wide.foo` past the narrow reach. `misc`/`resample`/`conv`/`norm`
     are each compiled twice, and `NN_WIDE` switches `_common.slang`'s
     addressing shim. The wide copy is the only thing in this tree that
     declares `OpCapability Int64`, which is why it is a separate module and
     why `Context::hasInt64()` gates it — the same containment the
     cooperative-matrix module uses. The narrow module is byte-for-byte what
     it was, so nothing below 4 GiB pays for this.
   - **refuse**, `check_span()`: GEMM's weights and attention's operands,
     neither of which is a full-resolution map.

   The wide kernel's own `uint` index is the next wall, at 2^32 elements.
8. No `%` on an integer that can be negative: it is `OpSRem`, which Vulkan
   leaves undefined there. NVIDIA divides unsigned, so `(x % w + w) % w` is
   right only when `w` is a power of two, and the validation layer is silent.

### Where each model sits

Measured by instrumenting `check_span` (bytes in the widest tensor a kernel
cannot split) and scaling. "narrow" is the 4 GiB reach; "wide" is 2^32 f32
elements, where the `_wide` kernels run:

| module | widest such tensor | narrow | wide |
|---|---|---|---|
| ALIKED | 512 B/px — the 128-channel aggregate | 2880² | 5792² |
| LoMa | 384 B/px — DaD's finest refiner input | 3344² | 6688² |
| Metric3D | 256 B/px, at the caller's resolution | 4096² | 8192² |
| MoGe | ~66 KB/token, independent of the image | ~64 650 tokens | ~258 000 |
| SAM | everything is sized by `img_size`, not the input | not reachable | — |

Past the narrow figure VRAM is the binding constraint, not addressing: ALIKED
at 5792² wants ~30 GB of arena.

A model whose map is `C` channels at full resolution hits the narrow reach at
`2^30 / C` pixels — 2880² at C=128, 2048² at C=256, 1448² at C=512 — so the
ceiling drops as a model gets wider. A dense full-resolution frontend (a
RoMa-class matcher, a higher-capacity MoGe) belongs on the wide path from the
start: give its new kernels `load_at`/`store_at` and its launchers
`span_entry`, and they inherit both.

## Testing

`tests/nn_ops_test.cpp` checks every kernel against an independent scalar CPU
implementation. A new op lands with a case there — the model layer treats this
API as trustworthy, and that is only true because of that file.
