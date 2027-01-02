# Testing

The native parity tests are the suite. The Python one this file used to
describe is gone -- see §3 for what it covered and what now does not.

CI (.github/workflows/ci.yml) runs the cpu-labeled ctest subset
(`ctest -L cpu`) on its Windows job only; GPU-labeled tests stay
manual -- hosted runners have no GPU. Two cpu-labeled tests
(trusted_tool_launch_test, subprocess_lifecycle_test) are excluded
via `-E` because they don't survive a GPU-less runner; both pass on
a dev machine with a Vulkan driver.

## 1. Native cross-backend parity tests (the important ones)

`src/backend/tests/*.cpp` — tools covering projection (fwd, bwd,
quant-grad), rasterization bwd, tile intersect, warp, FPBO, optimizer (general
+ geometry), densify, per-pixel train, PPISP, bilagrid, multi-scale loss, the
fused appearance chain and float16 / uint8 images (`appearance_parity check`
holds the fused chain to the per-stage kernels, and `pixel_format_parity`
holds every compact-format reader and writer to float32;
`mask_loss_semantics`, `reg_loss_underflow` and `fpbo_split_parity` are
self-checking rather than dump-then-compare: the first pins what an image mask
means in the loss, in both mask modes and with none; the second sweeps log
scales past every exp(scales) underflow threshold, down to -inf, and fails if
the per-splat regularizers hand the optimizer a NaN or push a splat below
kMinLogScale; the third steps FPBO and the non-fused optimizer path from the
same state and fails if they disagree, which is how the two update laws for
linear splat colour are held together),
meshing (activation, LBVH, occupancy/bisection/color, moment raster, the
per-camera samplers and the visibility cull), plus
`backend/tests/engine/` which drives the *real* engine end to end
(render parity, train parity, and three self-checking tools rather than
dump-then-compare: `engine_reset_state` trains the same scene twice across an
`engine_reset()` and the two must land in the same place,
`gt_bilagrid_sentinels` pins the GT bilateral grids' invariants -- one depth
scalar per camera, and the no-GT sentinels passing through untouched -- and
`bilagrid_split_batch` trains the same batches split and unsplit: every
camera's grid must move, and its grid and PPISP row must land in the same
place either way -- which holds only while both weigh a camera's image
gradient against its regularizers at the scale of one batch's mean loss).
`backend/vulkan/tests/` adds 3 Vulkan-only smoke tests (runtime, pipeline,
sort/scan).

`footprint_exact` is self-checking on both backends: every camera model
renders random 3DGUT and 2DGS splats twice through the real forward
rasterizer, binned and culled as the engine does and with every splat in every
tile, and the images must agree to one 8-bit level (a quarter level for the
centered panorama). The reference takes its visible set from the host, so a
splat the projection wrongly culls fails it too. The `noslab` and `nobox`
modes help identify which bound caused a failure (docs/notes/footprint.md).

`calib_warp_edge_mask` checks that no loss term reads the strip the calibration
warp pulls in from past the photo's edge, and that the compare view marks it,
with and without masks.
`missing_depth_supervision` is self-checking on both backends: missing and
all-zero reference depth must give zero depth loss and gradients, while valid
depth must retain finite supervision. It covers masks, multiple scales and
3-million-pixel frames.

`bilagrid_wide_index` is self-checking on both backends and needs ~7 GB of
VRAM: it fills an fp32 table past 2^30 cells and a q16 table past 2^31, and
every sampler family, TV, the fused optimizers, the q16 encode and the affine
init must agree with a small table holding the same grids at the same
256-cell phase. `SS_BILAGRID_WIDE=1` puts the samplers on their wide path at
any table size (CUDA's 64-bit instantiation, Vulkan's per-grid rebase), so
`bilagrid_parity` covers both paths; on Vulkan `SS_BILAGRID_SWEEP_CELLS=<n>`
also caps a whole-table sweep at n cells a dispatch.

`projective_depth_test` checks anchor projection invariance, depth descent,
bearing information, and packed observation indexing; it also supports the
dump/compare workflow below. `fpbo_parity` and `fpbo_split_parity` exercise
projective updates with compressed and full-precision optimizer state.
`noise_moments` checks zero mean, covariance, and temporal independence for
identical Gaussians in the exploration kernel.
`projective_camera_batches` checks host/device camera maps, coincident virtual
views, geometry-supervision fallback, and reset.
`projective_memory` checks lazy camera/state allocation, zero disabled GPU
capacity, release on disable, and enabled/disabled checkpoint restoration.
`projective_resume` checks that full checkpoints retain their anchors, moments,
and information. `eval_views_once` checks exact indexed traversal with CPU and
disk caches, and `masked_eval_metrics` checks valid-pixel normalization, SSIM
support, masked color fitting, several predictions' SSIM in one pass against
each alone, and the color fit against plain per-pixel normal equations.
`eval_score_parity` holds the device scoring (the color fit, L1 / PSNR / SSIM,
masked and not, the mask resample) to that host reference; `bench W H` times it. See
[projective depth optimization](notes/projective-depth.md) for the update and
evaluation definitions.

`checkpoint_ply` checks checkpoint filtering, row order, partial output chunks,
empty output, 8/16/32-bit SH with both packed layouts, and spherical-beta
lobes. Run with `OMP_NUM_THREADS=1` to check serial packing.
`./build_vulkan/checkpoint_ply . 2000000 8 1` times three saves of two million
synthetic splats with 8-bit SH and FPBO storage (last argument: 0 for per-cell
storage). Temporary outputs are removed. Timings include device readback and
buffered file writes, but not a durability flush to the physical drive.

**The same source builds under both backends.** Each file only touches
`backend::`, the generated launch declarations, and `Tensor.h`. The workflow
is dump-then-compare:

```bash
# on the CUDA machine
./build_cuda/projection_parity dump ref.bin
# on the target machine / device
./build_vulkan/projection_parity compare ref.bin
```

Inputs are deterministic, and comparison is tolerance-based — fast-math
exp/sqrt chains legitimately differ across compilers, and borderline-cull
flips change whole rows, so a small allowance for those is built in.

Two tests carry a **relative-RMS gate** alongside the per-element one, for the
same reason: they contain discrete per-pixel or per-splat decisions that flip
wherever an architecture's rounding differs from the reference's, so a handful
of large outliers is expected while the vector as a whole must still agree.
`msloss_parity`'s NMS / quantile / clip modes put an RX 7800 XT at 0.21% of
tight elements out of tolerance (max_abs 4.19) against 0% on NVIDIA Vulkan --
but 3.8e-4 relative RMS against 1.8e-7. A permuted or biased reference sits
orders of magnitude above that, which is what the RMS gate is there to catch.

`engine_train_parity` has two gates rather than one, because per-element
agreement is not something any implementation can hold across 12 optimizer
steps. The threshold-crossing kernels -- median depth, masked-tile skip, the
rasterize-bwd survivor batching -- flip a handful of pixels per step wherever
an architecture's rounding differs from the reference's, and Adam turns a
flipped gradient sign into a full-size parameter step, so the trajectories
separate. Measured against a CUDA reference (2026-08-25): NVIDIA Vulkan lands
0.003% of elements out of tolerance at 4.8e-7 relative RMS, while an RX 7800 XT
lands 4.4% at 1.4e-4 -- identically on amdvlk and RADV, and unchanged by
`RADV_PERFTEST=wave32`, so it is not a wave-size effect. The divergence starts
in `depth_loss` and `normal_loss` (discrete median-depth selection); `rgb_loss`,
`ssim` and `psnr` stay at 1e-7. An indexing or layout break, by contrast, puts
30%+ of elements out of tolerance at a relative RMS above 1. The RMS gate is
what keeps the test sharp; the element gate is loose enough to absorb the drift.

`msloss_parity` splits its reference into two channels. **Tight**: per-pixel
gradients (deterministic given the raw-loss sums, which enter them only through
smooth reduce math), the densification loss map in every mode, equal-shape
`v_ref_depth` / `v_ref_normal` scatters (one atomic per cell), and the quantile
outputs. **Loose**: `LossValues`, the SSIM display scalar, and scaled-GT
scatters, which accumulate atomically in a backend-specific order. Each config
runs twice and compares the second return, because the scalars come back
through a one-iteration-behind async readout on both backends. One expected
mismatch survives: the CUDA SSIM scalar sums over TILE-GRID positions, so an
image whose dims are not a multiple of the tile picks up zero-padded
out-of-image contributions that differ between the 24- and 16-wide tiles
(`ssim_cs` cfg). It is display-only; gradients and loss values are unaffected.

Several tools also take a `*_DUMP_GOT` environment variable
(`FPBO_DUMP_GOT`, `PPISP_DUMP_GOT`, `MSLOSS_DUMP_GOT`, `PWTRAIN_DUMP_GOT`,
`BILAGRID_DUMP_GOT`, `DENSIFY_DUMP_GOT`) to write the *actual* values
alongside the reference, which is how you diff a mismatch numerically instead
of guessing.

### Building them

```bash
# CUDA branch: opt-in
bash build_develop.bash -DSS_BACKEND=cuda -DSS_BUILD_BACKEND_TESTS=ON
# Vulkan branch: built unconditionally
bash build_develop.bash -DSS_BACKEND=vulkan
```

Each `.cpp` becomes an executable of the same base name in that backend's
build tree -- `build_cuda/` or `build_vulkan/` (`build/` on macOS).

### Cross-machine / cross-vendor runs

The comparison target is often a different machine (e.g. an AMD GPU box), and
often offline. The pattern that works:

1. Transfer a matching `slangc` to the target and point `-DSS_SLANGC=` at
   it — SPIR-V is compiled at build time and never committed, so the target
   needs a compiler, and the version is pinned.
2. Dump references on the CUDA host.
3. Copy the `.bin` files over and run `compare` on the target.

Keep reference dumps out of git (`parity_refs/` is gitignored).

### macOS / MoltenVK

All 17 parity tools pass against a CUDA reference on Apple silicon, at
essentially the Linux numbers (`engine_render_parity`'s blit channel: 0.157%
of bytes on macOS against 0.152% on Linux, cap 0.2%).

`engine_render_parity` used to fail here on that channel, and the failure was
worth more than its number: the viewer's grid and frustum lines came out
*fragmented on macOS only*. It was not antialiasing, which is what this
section claimed for a while. `vis_blit`'s BVH descent read the popped node
inside a two-iteration child loop, and SPIRV-Cross re-materialized that
threadgroup read once per child instead of keeping it — so the second child
was read after the first child's push had overwritten the slot, and the
descent walked into the wrong subtree. The `[ForceUnroll]` on both child
loops is what keeps the pop a value; see the first MoltenVK rule in
`src/backend/vulkan/README.md`.

Three tools -- `msloss_parity`, `optimgeo_parity`, `meshing_parity` -- pass
only because `VulkanContext::init()` turns MoltenVK's default Metal fast-math
off. `SS_VK_FAST_MATH=1` puts it back, and they fail again; that is the knob
to reach for when measuring what the setting costs.

Speed is a separate question from parity, and macOS answers it differently. Two
kernel choices that cost nothing elsewhere cost an order of magnitude here, and
both are measured at run time rather than assumed: the GEMM tiling
(`OpGemm.cpp`, `SS_NN_GEMM_KERNEL` pins it) and the matcher's dot product
(`integerDotProduct4x8BitPackedUnsignedAccelerated`, `SS_SFM_NO_DOT4` pins it).
With those, an M2 runs SAM 3 image encoding at 12x an RTX 5070 (7.4 s vs 0.64 s,
was 140x) and brute-force matching at 22x (43 vs 1.9 ms per 8192x8192 pair, was
64x); the matcher's remainder is DP4A, which Apple has no instruction for. The
third is "slangc `[unroll]`" in `src/backend/vulkan/README.md`.

### Under the Vulkan validation layer

`SS_VK_VALIDATION=1` turns on `VK_LAYER_KHRONOS_validation` in all three
Vulkan contexts (engine, SfM, inference), so one variable covers a whole
`sam extract` → `sfm auto` → `geometry` → `train` → `mesh` loop. The layer
comes with the LunarG SDK; Ubuntu's `vulkan-validationlayers` predates
extensions the inference layer uses. The inference context logs through a
debug messenger (`[vk-validation]`); the other two print the layer's own
`Validation Error:` lines, errors only unless
`VK_KHRONOS_VALIDATION_REPORT_FLAGS=error,warn,perf`.

Three things that cost time:

- The inference context turns the layer's handle wrapping off
  (`unique_handles`): NVIDIA 595 reads `vkCmdDecodeVideoKHR`'s codec `pNext`
  again at `vkQueueSubmit`, by when the layer's copy is freed, so a wrapped
  decode segfaults at its first submit.
- The deprecated `VK_KHRONOS_VALIDATION_ENABLES` / `VK_LAYER_ENABLES`
  variables make the layer ignore every new-style setting, that one included.
  Ask for Best Practices with `VK_KHRONOS_VALIDATION_VALIDATE_BEST_PRACTICES=true`.
- Synchronization validation (`VK_KHRONOS_VALIDATION_VALIDATE_SYNC=true`)
  only sees descriptor-bound resources and copies. The engine and the
  inference layer reach memory through buffer device addresses, so a clean
  run there says nothing about their barriers; SfM binds descriptors and is
  covered.

### At wave64

AMD GCN runs every kernel 64 lanes wide, and RDNA runs the `kWave64Entries`
kernels that way. An RDNA device stands in for GCN: dump each test's
reference at `SS_VK_SUBGROUP=32`, then compare at `SS_VK_SUBGROUP=64` on the
same device, so only the width differs. On a Ryzen 7000 iGPU (RADV,
2026-10-08) every dump-compare and self-checking test passed at 64, with
errors at the level of a wave32 run compared against itself (float-atomic
order): raster_bwd_parity max_abs 9.8e-4 against 7.3e-4, engine_train_parity
loose rel_rms 1.3e-10 against 1.4e-10.

## 2. GUI / viewer checks

The web viewer can be driven headlessly over the Chrome DevTools Protocol.
Headless defaults to SwiftShader; to exercise a real GPU, run against a real
display (`DISPLAY=:0`).

A scripted run that serves the viewer needs **`--keep-viewer-alive 0`**, or
the process hangs at exit waiting on it.

## 3. What is gone

The Python suite this document used to describe -- `tests/python/`, the
dataparser and step-config goldens, the trainer and web-viewer gates -- was
deleted with the Python trainer it compared against. There is nothing to run
and nothing to regenerate.

Its job has not gone away, though, and nothing covers it today:

- **The dataset parsers** had a golden over 4 formats x 4 config variants x 2
  splits, checking the frame set, poses, intrinsics, distortion, seed cloud
  and train-frame scalars. A native replacement would generate its fixtures
  from a fixed seed, as that one did, so it needs no dataset on the machine.
  Two of its checks needed no golden at all and are worth rebuilding first:
  the train and eval splits must partition the frames (a bug dropping frames
  from *both* sides leaves each side self-consistent), and every fixture
  format must describe the same scene.
- **`build_step_config()`** had a golden over 8 config variants x 4 run states
  x 20 steps straddling every warmup and decay boundary. Drift in a ported LR
  schedule used to fail there; now it shows up as a quality regression 20k
  steps into a run.

Both are `src/backend/tests/`-shaped work: deterministic input, committed
expectation, one executable. Neither exists yet.

## What to run before calling a change done

`train_config_test` checks built-in training presets, loading older configs,
omitting retired fields when saving, and rejecting invalid saved choices such
as GPU image caching. It runs without a GPU on either backend.

| change | gate |
|---|---|
| any kernel | CUDA build + Vulkan build + the relevant parity test on both |
| engine logic | both builds + `engine_render_parity` + `engine_train_step`-level check |
| config field | `train_config_test`; check `spirula train --help` and the GUI's All Options editor |
| training-loop logic | `TrainerCore.cpp` — `build_step_config()` is the only place it lives |
| build system | every mode in [build.md](build.md) |
| a comment you wrote | `python3 tools/check_comment_length.py` — the build runs it anyway ([lints](build.md#lints)) |
| `SS_FILE` or `SS_SOURCE_ROOT` | `source_path` on each toolchain — MSVC, GCC and nvcc spell `__FILE__` differently |
| a mesh format, or which colors it carries | `mesh_format_roundtrip` — writes every format and reads it back through the other implementation |
| a splat format (compressed PLY, SPZ, GLB, SOG), or what an export refuses | `splat_formats_test` (CPU) — every format written and read back within its quantization; rebuild the web viewer's WASM, which compiles the same decoders ([splat formats](notes/splat-formats.md)) |
| the UV atlas | `uv_atlas_split` — tens of thousands of charts that fail to flatten and must split |
| how a mesh loop over the cameras splits its points (`camera_loop_points`), or the steps bisection takes in one | a mesh made with `--num-threads 1` (threaded runs of one build differ) has the same hash with `SS_MESH_LOOP_MB=100` as without it, and as before the change; `mesh_stages` for bisection's point lists ([mesh field](notes/mesh-field.md)) |
| a preset field | `preset_roundtrip_test` |
| a `spirula sfm` detector, matcher or pair-selection option, or a quality preset value | `sfm_options_test` — every such row needs an owner the dataset panel draws, and the panel's boxes read their defaults from the same table |
| what a dataset run reuses or redoes | `dataset_plan_test` ([dataset reruns](notes/dataset-rerun.md)) |
| a batch row's shape or training overrides | `batch_process_test` |
| a command, an option of one, or how `spirula` dispatches (`app/Main.cpp`, `app/cli/`) | `cli_arguments_test` (CPU, not Windows): what the real binary does not know is named in an error, never ignored and never opens the window |
| what a typed-in command line becomes, or what a message may carry into it | `command_argv_test` — the message stays one argument and stays JSON-safe |
| the home screen's recent list, or how `gui.conf` stores it | `recent_list_test` |
| a per-cell optimizer launcher (Vulkan) | `SS_OPTIM_SLICE_CELLS=2048` on `optim_parity` / `optimgeo_parity`, which forces the multi-slice path only an SH buffer past ~24M splats would otherwise take ([SH layouts](notes/sh-quant-layout.md)) |
| a launch through `dispatch_budgeted` (Vulkan), or a new one | its parity tool under `SS_SUBMIT_BUDGET_MS=0.01`, which splits every budgeted launch after its entry's first into ranges of one slice (`SS_VK_VERBOSE=1` prints the dispatch-base pipelines that ran them); compare against a dump made without it ([submit budget](notes/gpu-submit-budget.md)) |
| which frames ffmpeg is asked for under an adaptive plan (`app/FrameClock.h`) | `frame_clock_test` (CPU): the `select` expression against the clock, frame by frame |
| H.265 reference handling | `hevc_reference_retention_test` on a non-NVIDIA Vulkan video-decode device with `SS_ENABLE_PATENTED=ON` |
| H.265 encode dimensions or HEIF image correctness | `hevc_sps_crop_test` (CPU) and `heif_test` (non-NVIDIA Vulkan encode/decode); fixtures are generated at runtime |
| what a crash report names its frames (`app/CrashLog.cpp`) | `crash_log_test` (CPU, not Windows): a child dies three known ways and the parent reads its report |
| `run_process`, `ProcessPipe`, `ProcessReader` or `ProcessDuplex` | `subprocess_lifecycle_test` (CPU): cancellation and owner death stop nested children too |
| the web viewer's `HttpServer` | `http_server_test` (CPU, not Windows): a connection that never sends stalls neither other requests nor `stop()` |
| how a laser scan's depth and normal maps are drawn (`app/ScanDepth.h`, `scandepth/`) | `scan_depth_test` (CPU); `scan_depth_gpu_test` holds the device to the host for every lens model, on each vendor's GPU at hand (`SS_VK_DEVICE`) |
| how masking or depth/normal work is split across GPUs | `inference_worker_test`, `inference_worker_devices_test`, `mask_worker_manifest_test`, `geometry_model_budget_test` (CPU); `mask_worker_parity_test` with a cached model on one GPU, then two |
| anything | one short training run per backend on a public scene |

## H.265 retained-reference regression

With patented decoding explicitly enabled, run `build_vulkan/hevc_reference_retention_test`
on a supported **non-NVIDIA Vulkan device** advertising H.265 Main and Main10
video decode (on Windows, use `build_vulkan\hevc_reference_retention_test.exe`).
Build with `build_develop.bat -DSS_BACKEND=vulkan -DSS_ENABLE_PATENTED=ON`
on Windows or the corresponding `build_develop.bash` command on Linux.
The committed 320×180, 72-frame fixtures in `src/video/tests/data/` are
synthetic FFmpeg `testsrc2` clips, not private recordings. The test checks
software-decoded RGB pixels in both the full run and after seeking backward
across GOP boundaries; an exit code alone is not a pixel-correctness check.
It requires an actual video-decode-capable GPU, not a CPU-only test runner.

To regenerate either `hevc_main_retention` (8-bit `yuv420p`) or
`hevc_main10_retention` (10-bit `yuv420p10le`), substitute `<format>` and
`<name>` in these commands; FFmpeg must have `libx265`:

```sh
ffmpeg -f lavfi -i 'testsrc2=size=320x180:rate=24:duration=3' -pix_fmt <format> -c:v libx265 -preset medium -crf 20 -x265-params 'keyint=24:min-keyint=24:bframes=4:ref=4:scenecut=0:pools=2:log-level=error' <name>.mp4
ffmpeg -i <name>.mp4 -vf 'select=eq(n\,22)+eq(n\,46)' -fps_mode passthrough -frames:v 2 -pix_fmt rgb24 -f rawvideo <name>.rgb
```

At POC 24, the short-term RPS retains four pictures marked unused by the
current picture; following pictures use them. The second GOP exercises
retirement and slot reuse. The Main10 test failed before the correction
(frame 22: 10.53 dB PSNR against software) and passes with retained references;
the threshold is 28 dB to allow host/GPU color-conversion differences.

## H.265 encode cropping and HEIF round trips

These regressions generate their inputs at runtime; no downloaded images,
binary fixtures, or FFmpeg installation are needed.

```bat
build_develop.bat -DSS_BACKEND=vulkan -DSS_ENABLE_PATENTED=ON
build_vulkan\hevc_sps_crop_test.exe
build_vulkan\heif_test.exe
```

On Linux, use `bash build_develop.bash` with the same options and run the
executables under `build_vulkan/` without `.exe`.
`hevc_sps_crop_test` is CPU-only and is also registered with CTest's
`headless` label. It checks crop arithmetic, preserved SPS syntax, sub-layer
profile/level records, emulation prevention, and rejected malformed inputs.
`heif_test` requires a supported non-NVIDIA Vulkan H.265 encode/decode device;
a skipped round trip is not GPU acceptance.

Keep the HEIF fixture's 256×160 tiles and its 32 dB PSNR threshold. On AMD
Radeon AI PRO R9700, the encoder's minimum width is 384: applying a 128-pixel
conformance crop before encoding produced a 256-wide CTB grid while the SPS
advertised 384. Encoding uncropped and setting the display crop only in the
returned SPS preserves the coded grid. The grid/rotated-tile checks measured
8.0/13.7 dB before this correction and 47.9/47.5 dB afterward. The same test
also checks grid assembly, crop, rotation, mirroring, dimensions, and EXIF.

## CPU-only training holdout regression

`data_manager_validation_test` generates two RGB images and checks that disk
prefetch delivers 64 training steps without pulling in the held-out view.
It also covers CPU caching, including a reused batch slot that must come back
zeroed for an image without a normal map, an empty holdout, indexed fetch,
teardown with a full ready queue, and retry or abort after a missing-file error. No GPU,
models, or input dataset are needed.

```sh
ctest --test-dir build_vulkan -R "^data_manager_validation_test$" --output-on-failure --no-tests=error
```

## CPU-only subprocess lifecycle regression

`subprocess_lifecycle_test` builds in the existing Vulkan development tree,
independently of GUI, SAM and patented-feature options. Its target links only
the C++ runtime, native OS process APIs and threads; execution needs no GPU,
models, FFmpeg, Python, network or dataset. Normal Vulkan configure-time
prerequisites still apply (see [build.md](build.md)).

From the repository root, with the normal native compiler environment active
(an MSVC developer shell on Windows):

```sh
cmake -S . -B build_vulkan -DSS_BACKEND=vulkan -DSS_ENABLE_PATENTED=OFF
cmake --build build_vulkan --config Release --target subprocess_lifecycle_test
ctest --test-dir build_vulkan -C Release -R "^subprocess_lifecycle_test$" --output-on-failure
```

The executable re-launches itself in synthetic helper modes, including a
child that natively spawns a nested child retaining inherited output handles.
Readiness is acknowledged through PID files in a unique temporary directory
whose name contains spaces; no fixed startup sleeps determine success.
For each of `run_process`, `ProcessPipe`, `ProcessReader` and `ProcessDuplex`, it checks:

- Cancellation (`run_process`) or explicit `kill()` (pipe/reader/duplex) stops both
  child and nested child, does not report success, and returns without hanging
  on inherited pipes.
- Abrupt owner death (`TerminateProcess` on Windows, `SIGKILL` on POSIX) stops
  both child and nested child without relying on owner destructors.
- Cancellation and owner death also stop a chain whose child itself uses
  `run_process` to launch the synthetic tree.
- Direct-child exit cleans up a descendant retaining output pipes, allowing
  reader EOF and successful `finish()` without hanging.
- Cancellation still works after both child and descendant close stdout/stderr
  while remaining alive.
- An independently spawned unrelated process remains alive.

`ProcessDuplex` also checks binary request/response round trips with stderr
delivered separately as diagnostic lines, that `kill()` unblocks a read and a
4 MiB write already in flight on other threads (both fail and `finish()` returns
nonzero), and that destroying it without `finish()` stops the tree.

Normal completion separately checks merged stdout/stderr including a final
unterminated line, preserved nonzero exit codes, exact reader bytes, and pipe
stdin delivery followed by EOF. These assertions reject partial output or
failed work being treated as successful completion.

Every long-lived synthetic process holds an exclusive native file resource.
The runner must reacquire those resources immediately after `run_process` or
`finish()` returns, without polling or a grace period. `kill()` is a cancellation
signal; `finish()` is the resource-reclamation barrier. Only abrupt owner death
uses an eventual termination deadline, because no API return exists to join.
Resource checks distinguish stopped work from unreaped POSIX zombie PIDs.

Each readiness/exit wait has a five-second failure deadline; CTest has a
600-second overall timeout. The supervisor cleans up surviving fixtures after
each case. Linux uses a child subreaper to reap orphaned synthetic descendants;
other POSIX hosts rely on their system orphan reaper. It is a synthetic
regression: it does not cover real FFmpeg, application output cleanup, escape
via new sessions, or any GPU pipeline. POSIX descendants that close the
inherited lifecycle lease descriptors or discard their associated environment
metadata are outside the synchronous nested-cleanup guarantee. Windows waits
on retained job-member process handles; teardown of raw descendants that
already exited before the membership snapshot is outside that guarantee.

## Local inference worker checks

`inference_worker_test` needs no GPU, model or license. It runs real child
processes and checks dynamic dispatch to children of unequal speed, exact task
and output ownership, separate diagnostic and protocol streams, byte-exact
frames containing newlines (the child's stdout starts in text mode on Windows),
complete response acknowledgement, output-family rejection, byte and frame
admission limits, worker death (including a nonzero exit after a valid
response), and cancellation while a response is blocked or acceptance is slow.
`inference_worker_devices_test` checks which GPUs Auto, None and an explicit
list give workers. `geometry_model_budget_test` checks the host memory reserved
for an ONNX geometry model: each external weight file is charged once, unrelated
files are not, and a missing one is refused.

`mask_worker_manifest_test` (`mask_worker_parity_test --manifest-check`) needs
`SS_BUILD_SAM=ON` but no GPU, model or license. It round-trips the JSONL input
and output records mask workers exchange, including escaped path characters and
a sequence manifest larger than the 1 MiB transport frame, and rejects
oversized, truncated and empty records. Write records with `JsonWriter(false)`:
the default pretty format contains newlines, which the record writer rejects.

`dataset_prep_test` also checks the mask workers' output ownership preflight:
paths too long once staged, duplicate stems, aliases (relative/absolute,
lexical, directory symlinks, and Windows case and extended-path forms), and
that existing masks are kept.

```sh
cmake --build build_vulkan --config Release --target inference_worker_test inference_worker_devices_test geometry_model_budget_test mask_worker_parity_test
ctest --test-dir build_vulkan -C Release -R "^(inference_worker_test|inference_worker_devices_test|mask_worker_manifest_test|geometry_model_budget_test)$" --output-on-failure
```

`mask_worker_parity_test` needs a SAM 3 or BiRefNet checkpoint the application
has already downloaded. It masks synthetic images in-process, then through one
worker process per given GPU, and requires byte-identical train and feature
masks, for independent images and for one tracked sequence (with a click seed
for SAM 3), plus a clean worker exit. Run it on one GPU first, then on two of
the same model; `spirula sam devices` lists the UUIDs. A failed run keeps its
scratch directory and prints its path. `spirula geometry --check` includes the
worker publication cases: an image's staged maps complete together or not at
all, and unmarked maps still need `--overwrite`.

```sh
build_vulkan/mask_worker_parity_test /path/to/sam3-q4_0.ggml uuid:<32 hex digits>
build_vulkan/mask_worker_parity_test /path/to/sam3-q4_0.ggml uuid:<first>,uuid:<second>
build_vulkan/spirula geometry --check
```

Byte equality is only expected between identical GPUs. Different GPU models
need a mask/depth tolerance and a visual check instead.

## Profiling

`SS_PROFILE=1` enables the env-gated per-stage timing breakdown
(H2D / D2H / D2D / memset / device / host). Header-only, works on both
backends — the right first tool when a backend is unexpectedly slow rather
than wrong.

Above that table both backends print **GPU time by kernel**, so the two are
directly comparable without a profiler. Vulkan brackets each dispatch with
timestamp queries; CUDA does the same with a CUDA event pair, injected by
`-Wl,--wrap=cudaLaunchKernel` (`backend/cuda/KernelProfilerCuda.cu`) so no
launch site is instrumented by hand and CUB's kernels are covered too. Rows
aggregate over template arguments / specialization constants, which is what
makes a CUDA row and a Vulkan row the same thing.

Two caveats on reading those numbers against each other. The intervals
include the gap before each kernel starts, so their sum runs a little over
the device-wait total. And a training run is **not** reproducible: atomic
order moves the trajectory, and the rasterization and sort kernels then see a
different scene — `rasterize_fwd` has been seen to move 70% between two runs
of the same binary. The image-sized kernels (losses, bilagrid, PPISP, FPBO)
hold to ~1%, so they can be A/B'd from a training run directly; for the rest
use the benchmark tools, which fix the workload:

```bash
./build_vulkan/raster_bench [num_splats] [iters] [macro_log2] [cut] [scene] [2d|3dgut] [width] [height] [dist] [dump|-] [depth_grad]
./build_vulkan/fpbo_bench [num_splats] [iters] [sh_degree] [sb_lobes] [fpbo|qgrad|adam]
./build_vulkan/image_loss_bench [mode] [width] [height] [iters] [dump]
```

`train_forecast_replay <trace> [every_steps]` is not a test either: it runs
the trainer's VRAM forecast and its ETA over a run recorded with
`SS_FORECAST_DUMP=<file>` and prints what each projected against the peak the
run reached and the time the rest of it took (docs/notes/train-forecast.md).

`fpbo_bench` defaults to fused projection backward and Adam. `qgrad` measures
the separate quantized projection backward, including gradient clears and
camera-range preparation; `adam` measures only the separate quantized SH Adam
update. Both separate modes use the per-cell-block value/state layout.

`raster_bench` fixes projection, intersections, forward state and incoming
pixel gradients. `scene` selects `mixed`, `tiny`, `large`, `heavy_tail`,
`clustered` or `transparent`; it prints tile-list length percentiles.
`dist` is 0 (off), 1 (depth) or 2 (depth and RGB); `cut` selects the 2D
kernel cutoff. Backward timings include accumulation weights, with a
separate measurement enabling the maximum-weight output. The optional dump
contains world gradients, screen gradients, accumulation weights and maximum
weights. `depth_grad=0` omits the incoming render-depth gradient; distortion
gradients remain independent. Use `-` to omit the dump when setting this flag.
Each stage warms the device for at least 100 ms after lazy pipeline creation.
Sweep both primitives and distortion settings when changing the
raster schedule; a speedup on one footprint distribution is insufficient.

`image_loss_bench` fixes images, incoming gradients and a 16x16x8 grid.
Modes `ssim` / `ssim_bt` include the single-scale L1/SSIM loss stack and its
contrast-structure map; `_u8` and `_f16_u8` suffixes select image formats.
`bilagrid` uses the PPISP grid sampler, `affine` the affine sampler; `_q16`
selects quantized cells. Both include forward and v1 backward with target
tile size 4. `ppisp:<type>` measures standalone PPISP, and
`appearance:<type>` measures the background/color-space/PPISP chain;
`appearance:off` disables PPISP. Types include `no_crf_no_vig`, `no_crf`,
`original` and `rqs`. The dump contains the RGB gradient followed by the
loss map, grid gradient, or PPISP parameter gradient (and transmittance
gradient for the appearance chain). Non-multiple image sizes exercise tile
edges; parity tests additionally cover masks, odd and single-layer grids,
multiple cameras and subgroup widths 8–64.

A run that trains also prints a VRAM breakdown after the timing table: pool
capacity per `VramCategory` (`src/core/PoolSlots.h`), the scratch buffer, the
driver's process figure, and the twelve largest buffers. The pool never
shrinks, so those are training peaks, not the numbers at exit. Both front
ends emit it — the CLI at the end of the process, the GUI when its window
closes.
