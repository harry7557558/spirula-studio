# Documentation index

Start at [`../AGENTS.md`](../AGENTS.md) for orientation. This directory holds
the detail.

| document | what it covers |
|---|---|
| [architecture.md](architecture.md) | layers, data flow, engine state, where each responsibility lives |
| [notes/instantgs.md](notes/instantgs.md) | native InstantGS training, geometry supervision and performance measurements |
| [build.md](build.md) | the build matrix, every option, per-platform notes |
| [backends.md](backends.md) | the CUDA/Vulkan seam, coverage, pointers to the authoritative backend docs |
| [codegen.md](codegen.md) | the four generators, what they own, and the invariants |
| [datasets.md](datasets.md) | supported dataset layouts and how they are parsed |
| [i18n.md](i18n.md) | shipping a localized build: `SS_DEFAULT_LANG`, `SS_FONT_CJK`, what is translated |
| [run-records.md](run-records.md) | what a training run leaves on disk: `logs/train_*.log` and `run.json` |
| [testing.md](testing.md) | native parity tests and the CUDA-vs-Vulkan reference-dump workflow |
| [notes/rename-and-i18n-plan.md](notes/rename-and-i18n-plan.md) | the Spirula Studio rename, 13-locale localization, and retiring the Python client |
| [notes/pose-normalization.md](notes/pose-normalization.md) | orientation/centering: what the native parser implements, and the kept reference for what it doesn't |
| [notes/compare-view.md](notes/compare-view.md) | showing several models at once: engine scene slots, the shared navigation frame |
| [notes/cloud-registration.md](notes/cloud-registration.md) | placing one model onto another with no initial guess: search, refinement, when it refuses |
| [notes/2dgs.md](notes/2dgs.md) | the 2DGS surfel primitive: how it rides the eval3d path and 3DGS storage, the fragment, the preset weights and the measurements behind them |
| [notes/mesh-field.md](notes/mesh-field.md) | the meshing field: the per-pixel depth profile, how the cameras' views are fused, the density term, sealing free space no camera connects to; what was tried |
| [notes/tsdf.md](notes/tsdf.md) | TSDF meshing: adaptive fusion over the splat samples, the uniform-grid volume of the 2DGS paper, and how each compares with the opacity field |
| [notes/mesh-merge.md](notes/mesh-merge.md) | the mesh merge: edge collapse under footprint, thickness and colour limits, its block-parallel queue, results |
| [notes/mesh-check.md](notes/mesh-check.md) | `spirula mesh --check`: what counts as a bad mesh, where the mesher made them (crossings, duplicates, slivers, holes) and the cleanup that removes them, results |
| [notes/spherical-beta.md](notes/spherical-beta.md) | spherical-beta lobes: the colour row they share with SH, training, rotation, the PLY layout, results |
| [notes/spherical-voronoi-skybox.md](notes/spherical-voronoi-skybox.md) | the spherical Voronoi skybox: the function, its seed and rates, the tile-culled kernels, speed against the SH skybox |
| [notes/s-cielab.md](notes/s-cielab.md) | the S-CIELAB alternative to SSIM: colour pipeline, blur radii, the `auto` densification map |
| [notes/batch-size.md](notes/batch-size.md) | images per step: the rule on the image count, the measurements behind it, the late rate drop, what did not work |
| [notes/training-speed.md](notes/training-speed.md) | `--speed`: shorter runs on a schedule played faster at raised rates, `--reset-split-parent`, `--min-relocate-fraction`, the measurements behind them, what did not help |
| [notes/pca-reg.md](notes/pca-reg.md) | the local-PCA surface regularizer (PCAsplat): its terms, the six ways of finding neighbours, and what each costs |
| [notes/flip.md](notes/flip.md) | the FLIP alternative: the viewing distance that makes its filters 11x11, where it departs from the reference, its two densification maps |
| [notes/calib-warp.md](notes/calib-warp.md) | a per-image smooth warp of the ground truth that absorbs calibration residual, its Gauss-Newton fit, the aligned eval metrics (`al_`, `alcc_`), results and what was dropped |
| [notes/ssim-blur-tolerance.md](notes/ssim-blur-tolerance.md) | blur-tolerant SSIM, so blurry photos stop blurring the scene; the loss and map study behind it on degraded mip-NeRF 360 scenes |
| [notes/web-viewer-robustness.md](notes/web-viewer-robustness.md) | what web viewers draw differently, training on PlayCanvas's kernel for part of the steps, the peak-weight noise gate, the per-coefficient SH reg, and what did not help |
| [notes/vram-splat-x-pixel.md](notes/vram-splat-x-pixel.md) | what the largest scratch category costs per element, the bitmask compaction, and the measured dead ends |
| [notes/vram-high-res.md](notes/vram-high-res.md) | the per-pixel half of VRAM: the fused appearance chain, float16 images, what a 60 and a 120 MP image cost |
| [notes/color-transfer.md](notes/color-transfer.md) | linear storage vs the output tone curve, how linear colour is stepped (`--sh-relative-step`), the dynamic range a curve buys, why its clip is straight-through, and what a blown photo pixel is taken to measure (`--loss-saturation-threshold`) |
| [notes/gui-editing-plan.md](notes/gui-editing-plan.md) | editing in the GUI: the selection seam every tool shares, transforms, mask editing, trajectories, and the order to build them in |
| [notes/gui-automation.md](notes/gui-automation.md) | driving the GUI from a script: the imgui item hooks, the loopback control surface, `tools/guictl.py` and the MCP server |
| [notes/sfm-in-process-plan.md](notes/sfm-in-process-plan.md) | running SfM inside the GUI: the library seam, the input manifest, and what manual ties need |
| [notes/sfm-quality-review.md](notes/sfm-quality-review.md) | initial source review, ranked hypotheses for SfM quality and merge robustness, and the prototype evaluation protocol |
| [notes/sfm-quality-experiments.md](notes/sfm-quality-experiments.md) | selected SfM defaults, ranked prototype tradeoffs, calibration/rendering results, regressions, and resource costs |
| [notes/gpu-crashes.md](notes/gpu-crashes.md) | crashes that start outside the program: what crash.log records, the Vulkan layers turned off at startup, and a device lost while decoding video |
| [notes/rosbag.md](notes/rosbag.md) | ROS bags: the three containers, the timing faults a recording has and what is done about each, which cameras are a rig, CameraInfo as COLMAP, what extraction writes |
| [notes/lidar-slam.md](notes/lidar-slam.md) | a bag's raw LiDAR followed into a cloud and a track: the filter, thinning by range, clock lag and drift, loops, the camera on the rig, and placing a model or another scan by shape |
| [notes/slam-pass.md](notes/slam-pass.md) | following the camera through a video before reconstructing: the tracker, frames kept by overlap, track-seeded mapping and how its loops are closed |
| [notes/](notes/) | design notes for individual subsystems |

Authoritative documents that live next to their code rather than here:

- `src/backend/README.md` — the backend seam design.
- `src/backend/vulkan/README.md` — the Vulkan
  backend in depth: device baseline, capability variants, memory model,
  atomics, Slang notes, kernel coverage. **The single most detailed document
  in the repo**; read it before touching Vulkan code.
- `src/app/README.md` — working notes on the
  standalone CLI and the native GUI.
- `src/i18n/README.md` — how a translation is a type, the `ui::` wrapper rule,
  and how to add a language. **Read before adding interface copy.**
- `assets/fonts/README.md` — the embedded UI font, why it is renamed, and the
  CJK faces.
- `viewer/README.md` — the standalone WebGL2/WASM viewer.
- `reference/scripts/README.md` — dataset preprocessing tools.
