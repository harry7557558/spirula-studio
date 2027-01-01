# Building

`CMakeLists.txt` + `cmake/` builds every artifact: the engine, both
backends, the CLI, the GUI, the meshing tool and the parity tests. There is
no second build system and nothing to keep in sync with one.

The source list lives apart from it, in `cmake/sources.txt`: a plain list of
glob patterns relative to the repo root, read line-by-line by
`cmake/SsSources.cmake`. Adding a source directory means editing that file
once.

Two files that belong to `src/app/` are in that list on purpose:
`app/webviewer/*.cpp` and `app/TrainerCore.cpp`. They live in the engine
library so every app target shares one build of them rather than each
compiling its own copy.

Always build through the dev scripts.

`spirula --licenses` prints the license of every piece of third-party code
compiled into the build, with its copyright notice: AprilTag (BSD-2-Clause),
the OpenCV Apache-2.0 license for its ArUco tables, Zstandard (BSD-3-Clause),
GoPro Labs' GP-Log2 LUT generator (Apache-2.0), the RoMa v2 and FlexGlue
ports and `npy.hpp` (MIT) where those are built, and in GUI builds Dear ImGui
(MIT) and the embedded fonts (SIL OFL 1.1: Source Sans 3, Source Code Pro,
Noto Sans CJK). With the inference layer it then prints the licenses of the
model weights Spirula can download: SAM 2.1, Grounding DINO and BiRefNet. These
texts travel with the executable on both backends, including headless builds.
Nobody is asked to accept them. `tools/gen_license_texts.py` reads the vendored license files
directly; regenerate its committed output when those files change.
`LICENSES/MIT-ImGui.txt` is Dear ImGui's LICENSE.txt at the tag
`cmake/SsApps.cmake` fetches; copy it again when that tag moves.

## CMake layout

`CMakeLists.txt` is just the running order; the logic lives in `cmake/`:

| file | what it does |
|---|---|
| `SsOptions.cmake` | options (`SS_BUILD_GUI`, `SS_DEBUG_SYMBOLS`, …), backend selection, tree paths (`SS_ROOT`, `SS_CSRC`, …) |
| `SsSources.cmake` | `ss_collect_sources()` — expands `sources.txt` with `CONFIGURE_DEPENDS` |
| `SsBackendCuda.cmake` | Torch probe, CUDA arch detection, flags, the `csrc` library, CUDA-side parity tools |
| `SsBackendVulkan.cmake` | portable engine static library, slangc + SPIR-V embed, `ss_backend_vulkan`, the Vulkan-side tests |
| `SsSlang.cmake` | `ss_find_slangc()` — pinned version, PATH lookup, fetch on miss |
| `SsEmbed.cmake` | `ss_embed_file()` — bake a file into a byte-array header |
| `SsApps.cmake` | the `spirula` executable — every tool the build has, in one binary (backend-agnostic) |
| `SsPackage.cmake` | the `macos_app` / `macos_dmg` targets ([Packaging](#packaging)) |
| `SsMacBundle.cmake` | `ss_mac_prefer_static()` — the static linking a one-file bundle depends on ([Packaging](#packaging)) |
| `SsWarnings.cmake` | compiler warnings on the project's own sources, not vendored code ([Warnings](#warnings)) |
| `SsChecks.cmake` | the source lints ([Lints](#lints)) — included last, so every target above depends on them |

Exactly one backend module runs. It leaves behind `SS_WITH_TORCH` and
`SS_APP_LIBS`, which is the whole contract `SsApps.cmake` depends on.

## Dev builds

```bash
# Linux
bash build_develop.bash [--app-only] [cmake args...]
# Windows (plain cmd prompt; locates VS via vswhere, calls vcvars64)
build_develop.bat [--app-only] [cmake args...]
```

Use `--app-only` to build just `spirula` and its dependencies, including the
embedded shaders and [source checks](#lints). It selects `--target spirula`
for this invocation only. Omit it on the next build to build the tests and
other default targets too.

Both scripts run codegen first when Python is available (the generated files
are committed), then configure and build into the tree `SS_BACKEND` names:
`build_cuda/` or `build_vulkan/`.
macOS has one backend and uses a single `build/`. The scripts pick the
directory themselves — a `-B` of your own reaches CMake but not the build step
that follows, so select the tree with `SS_BACKEND`, not with `-B`.
Both scripts cap the job count by free memory (~750 MB/job): on Linux the
tighter of `MemAvailable` and any cgroup limit, on Windows the tighter of free
RAM and free commit, since cl and nvcc fail "out of heap space" at the commit
limit with RAM still free. They pass that figure to the configure as
`SS_BUILD_FREE_MB`, which sizes the slangc pool (~3.5 GB/job).

Compiler warnings are errors (`SS_WARNINGS_AS_ERRORS`, on in a plain CMake
build too). If your compiler raises a warning ours do not and stops the build,
`--allow-warnings` builds anyway and only prints it (plain CMake:
`-DSS_WARNINGS_AS_ERRORS=OFF`); please report the warning. CI passes
`--warnings-at-end` instead: the build compiles everything, prints the
distinct warnings, then fails. It also fails on a note that follows no
warning or error, such as GCC's `-Wpsabi` or `#pragma message`, which
`-Werror` lets through. That flag runs the build through
`tools/check_build_warnings.py`, so it needs Python. Switching between these
modes recompiles everything once.

## The matrix

| goal | command |
|---|---|
| CUDA CLI + GUI | `bash build_develop.bash -DSS_BACKEND=cuda` |
| Vulkan CLI + GUI | `bash build_develop.bash -DSS_BACKEND=vulkan` |
| Vulkan, no window | `bash build_develop.bash -DSS_BACKEND=vulkan -DSS_BUILD_GUI=OFF` |
| parity tests | add `-DSS_BUILD_BACKEND_TESTS=ON` (Vulkan builds them unconditionally) |
| Vulkan GUI, everything on | `bash build_develop.bash -DSS_BACKEND=vulkan -DSS_ENABLE_PATENTED=ON` |

The two backends land in **separate trees**, so both can be built and tested
from one checkout and neither reconfigures the other.

## Options

| option | default | effect |
|---|---|---|
| `SS_BACKEND` | `cuda` | `cuda` \| `vulkan`. `vulkan` builds the portable engine layer + `backend/vulkan/` **without the CUDA toolkit**. |
| `SS_BUILD_GUI` | `ON` | the graphical application (`spirula` with no arguments); FetchContent's GLFW 3.5.1 (with `cmake/patches/`) + Dear ImGui v1.92.8 (needs network once). `OFF` builds only the command-line tools, which need neither a display nor GL and fetch nothing. |
| `SS_SEPARATE_TOOLS` | `OFF` | *also* build `spirula-sfm` and `spirula-sam` standalone — same code, but neither links the engine (24 MB vs the combined 61 MB) |
| `SS_BUILD_BACKEND_TESTS` | `OFF` | build `backend/tests/*` (CUDA branch; Vulkan always builds them) |
| `SS_DEBUG_SYMBOLS` | `OFF` | host `-g`, CUDA cubin lineinfo, `slangc -g2`. Bloats binaries substantially — profiling/debugging only. |
| `SS_CUDA_EMBED_PTX` | `OFF` | embed PTX beside the cubin in the CUDA fatbin. Only buys JIT onto an architecture the binary was not built for, and costs about a third of every object; the build already detects the local GPU. Turn on for a redistributable binary. |
| `SS_SLANGC` | *(empty)* | path to a `slangc` to use; empty means find on PATH and fetch the pinned release on miss/mismatch |
| `SS_SPIRV_PIN_LOADS` | `ON` on macOS, `OFF` elsewhere | keep a loaded value across a later buffer write under MoltenVK (`src/backend/vulkan/README.md`). `ON` elsewhere only tests the pass |
| `SS_BUILD_SFM` | `ON` for `vulkan`, `OFF` for `cuda` | `ss_sfm` + `spirula sfm` + `sfm_*_test`. Vulkan-only; a CUDA build can opt in if the Vulkan SDK is present. |
| `SS_BUILD_SAM` | `ON` for `vulkan`, `OFF` for `cuda` | `ss_nn` + `ss_sam` + `spirula sam` + `nn_ops_test` / `sam_pipeline_test`, the GUI's in-process masking, and LPIPS in the eval pass (`ss_lpips`). Same rule as SfM. |
| `SS_ENABLE_PATENTED` | `OFF` | `ss_video` — container demux (HEIF stills included) + `VK_KHR_video_decode_*`, and the `VK_KHR_video_encode_*` encoder behind `spirula encode`. **Read the note below before turning it on.** |
| `SS_SFM_REALS` / `SS_SFM_LOSSES` | all | trim the bundle-adjustment shader variant matrix while iterating (`src/sfm/README.md`) |
| `SS_WARNINGS` | `ON` | compile project sources with extra warnings ([Warnings](#warnings)) |
| `SS_WARNINGS_AS_ERRORS` | `ON` | fail the compile of a project source on any warning: `-Werror`, `/WX`, and nvcc's `-Werror=all-warnings` |
| `SS_CHECK_COMMENTS` | `ON` | run the comment-length lint on every build ([Lints](#lints)) |

### `SS_ENABLE_PATENTED`

Off by default, and deliberately. This repository is GPLv3, and `src/video/` —
the H.264 / H.265 / AV1 bitstream parsers, the HEIF container reader, the
Vulkan Video decode driver and the H.264 / H.265 encoder — is the one part of
it carrying third-party patent exposure (H.264/H.265 via MPEG LA and Access
Advance, AV1 via the claims asserted against AOMedia, and HEIF's container has
claims of its own). With it off, that directory is neither compiled nor
linked, and everything that wanted it falls back to an external **ffmpeg**:
`spirula sam extract` and the GUI extract frames with ffmpeg (the GUI tells
the user why), `spirula sam video` says so and exits, the render mode encodes
its videos with ffmpeg (or writes frames when there is none), and HEIC photos
are converted to JPEG by ffmpeg 7.0 or newer — without their EXIF, so SfM
starts with no focal-length prior.

Turning it on buys in-process GPU decoding and encoding: roughly 15× faster
frame extraction (a 127-second 1080p30 clip in ten seconds rather than
minutes), `spirula encode` for the render mode's videos, and no FFmpeg
dependency for inputs supported by the device. Devices without a video queue
(including MoltenVK on macOS) and unsupported codec profiles still decode
with external FFmpeg.
Nothing else in the build changes.

If you distribute binaries, decide for your jurisdiction and your users before
shipping one built with it on.

## Warnings

Project sources build with `-Wall -Wextra` on GCC and Clang (host code in
`.cu` files too, through nvcc) and `/W4` on MSVC. Code in `src/external/`
and FetchContent dependencies gets neither. Keep both backends building
without warnings on Linux, Windows and macOS: a build stops on the first
one, and CI fails after a build that printed any.

GCC misses several Clang warnings that fail the macOS job: unused private
fields and constants, a variable that is only ever incremented, and a defaulted
copy assignment with no copy constructor beside it.

The exceptions are in `cmake/SsWarnings.cmake`. `-Wmissing-field-initializers`
is off because Vulkan's `VkFoo info{VK_STRUCTURE_TYPE_FOO}` relies on zero
fill. MSVC's /W4 checks that GCC only enables with `-Wconversion`,
`-Wshadow` or `-Wpedantic` are off, so both compilers report the same kinds
of issue.

## Lints

The Bash script runs its own checks before configure. Both scripts rely on
CMake for the last three checks below, so a violation there stops the build
**after** configure. Python is optional for building a source checkout.

| check | what it refuses |
|---|---|
| `tools/check_ss_prefix.sh` | an `SS_*` name `<signal.h>` or `winuser.h` already owns (`tools/ss_reserved_names.txt`) |
| `tools/check_i18n.sh` | a text-bearing ImGui call that skipped the `ui::` wrappers |
| `tools/check_font_coverage.py` | a translation that outgrew the embedded font subsets |
| `tools/check_comments.sh` | a comment citing a file that is not in the tree |
| `tools/check_file_macro.sh` | a bare `__FILE__` where [`SS_FILE`](../src/core/SourcePath.h) belongs |
| `tools/check_omp_threads.sh` | an OpenMP parallel region without `num_threads()`, which the [CPU thread limit](architecture.md#cpu-threads) needs |
| `tools/check_comment_length.py` | a comment block over the [budget](../AGENTS.md#budget) |
| `tools/check_winmacro.py` | an identifier `<windows.h>` defines as a macro ([`tools/windows_macros.txt`](../tools/windows_macros.txt)) |
| `tools/check_ui_text.py` | over-budget interface copy or unsupported English terminal characters |

`cmake/SsChecks.cmake` runs each enabled check once per build, even if no
source changed. A bare `ninja`, `make`, an explicit `--target spirula` and
the standalone viewer use the same checks. The comment opt-outs below
apply to both scripts as well as direct builds.

### The comment-length check

It reads the **uncommitted** diff — staged, unstaged and untracked alike — and
flags only the comment blocks those changes touch. Standing debt in a file you
did not open never blocks a build; `--all` lists it for a deliberate cleanup
pass. Divider rules, blank `//` lines and section banners do not count toward
a block.

```bash
python3 tools/check_comment_length.py          # what the build will say
python3 tools/check_comment_length.py --all    # the whole tree, for cleanup
SS_SKIP_COMMENT_CHECK=1 ninja -C build_vulkan  # skip it for one build
cmake -B build_vulkan -DSS_CHECK_COMMENTS=OFF  # or for a whole build tree
```

Neither escape hatch is a fix: the comment is still over budget, and the next
person to touch that file inherits it.

### The `<windows.h>` macro check

`<windows.h>` turns plain words into macros: `near` and `far` expand to
nothing, `small` to `char`, `ERROR` to `0`, `GetObject` to `GetObjectW`. A
variable, enumerator or method by one of those names breaks only the Windows
build, or silently changes it. The check lexes every C-like file in the
checkout, tracked or not, apart from build trees, `outputs/`, `src/external/`
and dot-directories, and flags each name in
[`tools/windows_macros.txt`](../tools/windows_macros.txt) outside a comment or a
literal. A function-like macro such as `RGB` counts only when `(` follows it or
the name is `#define`d, so an enumerator `RGB` passes.

Three things are exempt: a branch only Windows compiles (`#ifdef _WIN32`,
`#ifdef _MSC_VER`), where Win32 code spells `TRUE` and `INFINITE` on purpose
and the Windows compiler sees every line; a branch Windows never compiles
(`#ifndef _WIN32`, `#ifdef __APPLE__`); and Slang and Objective-C++ files,
which never meet the header. The check takes about half a second and has no
skip switch: rename the identifier. A name added to the list should come from
the SDK headers, as the list's header describes, not from memory.

A `cannot lex` or `unbalanced` report means the lexer lost its place. Either
the file has a syntax error, or `tools/check_winmacro.py` needs a fix. It keeps
only the first branch of an `#if` when counting brackets, and evaluates nothing
else of the preprocessor.

## Targets

`spirula` — one executable holding every tool this build has, dispatching on
its first argument (`src/app/Tools.h`):

| | |
|---|---|
| `spirula` | the graphical application |
| `spirula <file-or-folder>` | the same, opening what was named |
| `spirula train` | the CLI trainer |
| `spirula sfm` | structure from motion |
| `spirula sam` | segmentation, tracking and frame extraction |
| `spirula mesh` | meshing (CUDA backend only) |

A copy or symlink named `spirula-sfm` runs that tool directly, so scripts
written against the separate executables keep working; `SS_SEPARATE_TOOLS`
builds those executables for real.

Libraries: `csrc` (engine; SHARED with Torch, STATIC without), `csrc_portable`
(Vulkan branch's torch-free engine objects), `ss_backend_vulkan`,
`ss_sfm`, `ss_nn`, `ss_sam`, `ss_video`, plus one executable
per file in `backend/tests/`, `backend/tests/engine/`, `backend/vulkan/tests/`,
`sfm/tests/`, `nn/tests/` and `sam/tests/`.

The GUI runs decoding, training and single-GPU masking in its own process.
Built-in reconstruction, depth and normals, dense points and meshing launch
the same executable as a child (`spirula sfm auto`, `spirula geometry`,
`spirula dense`, `spirula mesh`).

### Known: `SS_SFM_REALS=df` does not compile on Windows

slangc 2026.12.0.1 hits an internal error on all three `ba_df_*` variants under
Windows (`error[E99998]: Slang compilation aborted due to internal error`),
deterministically; `float` and `double` are fine, and all three build on Linux.
So `SS_SFM_REALS` defaults to `float;double` on Windows. The double-float real
is not the default (`--ba-real` defaults to `double`), so this costs nothing
unless someone asks for `--ba-real df`, which then reports "variant not built
into this binary". Not yet reduced to a minimal repro or filed upstream.

### Known: `sfm_mask_test` fails on Windows

Its mask-discovery case writes both `e.jpg.jpeg` and `e.jpg.JPEG` and asserts
which one is resolved. On a case-insensitive filesystem those are the same
file, so the assertion cannot hold — and a real Windows dataset cannot contain
both spellings either, so this is the test's assumption failing, not the
lookup. Every other `sfm_*_test`, `nn_ops_test` and `sam_pipeline_test` passes
on Windows.

## Backend specifics

**CUDA.** Needs a recent CUDA toolkit (+ a compatible MSVC on Windows).
Architectures come from `nvidia-smi --query-gpu=compute_cap`; override with
`-DCMAKE_CUDA_ARCHITECTURES`.

**Vulkan.** Needs the Vulkan SDK. No Python and no CUDA toolkit required.
Slang is pinned to a specific version (`SS_SLANG_VERSION` in
`cmake/SsSlang.cmake`); if the `slangc` on PATH doesn't match, CMake fetches the
pinned release. SPIR-V blobs are **never committed** — they are compiled at
build time (one `slangc` edge per blob, see `src/backend/vulkan/shaders/SpirvShaders.cmake`) and
embedded into the binary. On an offline machine, transfer a matching `slangc`
and point `-DSS_SLANGC=` at it.

**macOS.** Vulkan backend only, through MoltenVK; `build_develop.bash` works
as on Linux. Dependencies: `brew install cmake ninja libomp`. The last is
keg-only, so nothing finds it on its own — `build_develop.bash` passes
`-DOpenMP_ROOT` at the keg, and a build without OpenMP runs meshing, UV unwrap
and metrics serial. The binary targets macOS 13 (`CMAKE_OSX_DEPLOYMENT_TARGET`,
set in `CMakeLists.txt` before `project()`), not the build machine's own
version: libc++ and the SDK headers choose code paths by the target, so a
binary built for macOS 15 imports libc++ symbols that macOS 14 lacks. 13 is
the floor because MoltenVK reports `bufferDeviceAddress` (and float atomics)
only from macOS 13 on, and the training, SfM and inference contexts all
require it. Pass
`-DCMAKE_OSX_DEPLOYMENT_TARGET=<version>` or set `MACOSX_DEPLOYMENT_TARGET`
to change it. Five things are macOS-only in the build:
`cmake/SsVulkan.cmake` fetches a pinned universal MoltenVK and links it
*statically* (`SS_MACOS_VULKAN=static`, the default) so the binary carries its
own driver and copies to any Mac — the release tarball supplies the Vulkan
headers too, so nothing comes from Homebrew; `cmake/SsSlang.cmake` pins a
different Slang release (the one this project pins publishes no macOS assets);
`build_develop.bash` reads free memory from `vm_stat` rather than `/proc`;
`ss_i18n` links CoreFoundation, which `i18n/Locale.cpp` asks for the user's
locale; and `cmake/SsMacBundle.cmake` links the archive beside a dependency's
dylib, which is what keeps the bundle one file ([Packaging](#packaging)).

A static build has no loader, so it cannot load validation layers.
`-DSS_MACOS_VULKAN=loader` links the installed loader instead (needs
`brew install molten-vk vulkan-headers vulkan-loader`); the binary is then
tied to that install and is not redistributable. `-DSS_MOLTENVK_DIR=` points
at an unpacked `MoltenVK-macos` release for an offline build.

```bash
export CXXFLAGS="-nostdinc++ -isystem $(xcrun --show-sdk-path)/usr/include/c++/v1"
```

**Windows.** `build_develop.bat` always calls `vcvars64` even when `cl` is
already on PATH (an ambient `cl`/`INCLUDE` may reference an uninstalled SDK),
picks the newest installed CUDA toolkit unless `CUDA_PATH` is set, falls back
to the VS-bundled CMake/Ninja —
the torch extension build is not supported on Windows, and a broken torch
install aborts configure from inside `TorchConfig.cmake` (which `QUIET` cannot
suppress).

## Packaging

Only macOS has a packaging step, because only macOS has a form the binary is
not already in. A Linux or Windows build is one file that runs where it lands;
a Mac wants an `.app`, or the Dock shows a Terminal icon and Finder has no way
to launch it. The Linux dock's equivalent is a desktop entry, which the GUI
writes for itself when it starts (`src/app/gui/DesktopEntry.h`).

```bash
cmake --build build --target macos_app   # build/Spirula Studio.app
cmake --build build --target macos_dmg   # ... and the disk image around it
```

Both run `tools/package_macos.sh`, which is also usable directly
(`--build-dir`, `--out`, `--sign IDENTITY`, `--dmg`). It assembles the bundle
from the built `spirula` plus an icon resampled from `assets/icon.png` — via
`sips` and `iconutil`, which are in the base system, so packaging needs no
Xcode.

### Windows: the Visual C++ runtime

The Windows binary links the CRT dynamically, so the machine it lands on needs
the Microsoft Visual C++ Redistributable (`MSVCP140.dll`, `VCRUNTIME140*.dll`,
`VCOMP140.dll`). Most machines have one, and it is often years old.

MSVC 14.40 (VS 2022 17.10) made `std::mutex`'s and `condition_variable`'s
constructors `constexpr`: the storage is zeroed and `_Mtx_init_in_situ` is
never called. A redistributable older than 14.40 still locks through a vptr
that lives in that storage, so the first `lock()` reads through a null pointer
and the process dies before it draws a frame -- an
`ACCESS_VIOLATION ... reading 0x0` inside `MSVCP140.dll`, which
`SymFromAddr` reports against whatever export precedes the internal
`_Mtx_do_lock` (`Thrd_yield`, on some builds).

`cmake/SsOptions.cmake` therefore defines `_DISABLE_CONSTEXPR_MUTEX_CONSTRUCTOR`
for every MSVC target, which restores the runtime-initialised constructors.
Keep it global: one translation unit built without it is one crash. A quick
check on a built binary --

```bash
dumpbin /imports build_vulkan/spirula.exe | findstr _Mtx_init_in_situ
```

-- must print a line. If it does not, the define did not reach the build.

### The icon

`tools/make_icon.py` renders everything in `assets/` and is the only thing
that writes them; it needs `pip install taichi`, takes a few minutes, and
nothing in the build or in packaging imports it. Each platform takes a
different form:

| file | who reads it |
|---|---|
| `icon.png` | 1024², macOS canvas (824 of artwork, rounded). `package_macos.sh` resamples it into the bundle's `.icns` |
| `icon.ico` | compiled into the `.exe` by `src/app/app.rc`. The resource is named `GLFW_ICON`, which is what GLFW's Win32 backend looks up for the window class — so Explorer, the taskbar and the window all get it from this one line |
| `icon_128.png` | embedded and handed to `glfwSetWindowIcon` on X11 (`Artwork.cpp`). Not called on Windows, which already has the resource, nor on macOS, where GLFW answers `GLFW_FEATURE_UNAVAILABLE` — a window there has no icon of its own |
| `banner.png` | embedded, and drawn across the top of the GUI's home screen (`GuiApp::draw_home_banner`). Same shape and camera as the icon, framed wide and close |

The derived forms are committed rather than generated, because a Windows build
must not need Python. The two desktop ones are cropped past the macOS inset,
which would otherwise leave them a tenth smaller than every neighbour in a
taskbar. The banner carries no text — the product name and tagline are drawn
over it by ImGui, so they stay translatable.

Those files are the default design, *rainbow*. Settings > Icon & Banner
offers others, picked separately for the icon and the banner and kept in
`gui.conf`. They change the menu bar, About, the home banner, the window
icon on X11 and Windows, and the Linux launcher's icon; the macOS bundle
and the web viewers keep rainbow. `tools/make_icon.py --theme all` renders
them into `assets/artwork/`: a 256² PNG icon and a 1600×480 JPEG banner
each. `ss_embed_artwork()` in `cmake/SsApps.cmake` lists the ones the build
embeds; comment a name out there to leave that design out.

The bundle carries **one binary**. That is only honest because a default
macOS build links MoltenVK statically (`cmake/SsVulkan.cmake`) and swaps every
other dependency found as a dylib for the archive beside it
(`ss_mac_prefer_static()` in `cmake/SsMacBundle.cmake` — libomp today), and the
script checks rather than trusts it: `otool -L` output naming anything outside
`/usr/lib` or `/System/Library` fails the packaging, since a bundle missing a
dylib works on the build machine and nowhere else. Homebrew builds its archives
for the host alone, so a bundle linking one is arm64-only, and the archive is
compiled for the host's macOS rather than the deployment target (`ld` warns
that the object was built for a newer macOS). CI therefore builds libomp from
LLVM source for the target (`.github/workflows/ci.yml`). The bundle's
`LSMinimumSystemVersion` is the binary's own minimum, read with `otool -l`,
so an older Mac's launch error names the version the app needs.

Signing is ad-hoc (`--sign -`) by default. That is not optional decoration:
Apple silicon kills an unsigned arm64 binary on exec, and copying the
executable into the bundle invalidates whatever signature it had. It is enough
for a Mac the app is copied to directly, and *not* enough for one it is
downloaded to — the quarantine flag then wants a Developer ID signature and a
notarized bundle:

```bash
bash tools/package_macos.sh --build-dir build --dmg --sign "Developer ID Application: ..."
xcrun notarytool submit "build/Spirula Studio.dmg" --keychain-profile ... --wait
xcrun stapler staple "build/Spirula Studio.dmg"
```

Notarization needs a paid Apple Developer account, so it is not wired into the
build.

One behaviour is bundle-specific: a Finder launch inherits launchd's PATH
(`/usr/bin:/bin:/usr/sbin:/sbin`), which has no Homebrew in it, so COLMAP and
ffmpeg would be missing from an app that finds them fine when started from a
shell. `gui::add_desktop_search_paths()`
(`src/app/AppPaths.h`) appends the package managers' directories at
startup, after any PATH the process actually inherited.

## Build-time cost

The long poles are the biggest `.cu` translation units and the CUDA template
instantiation set in `src/instantiations/` (111 files). Splitting an oversized `.cu`
into function-named parts (see [codegen.md](codegen.md)) both improves
readability and parallelizes the build — no build-file edits needed, since
both builds glob `cmake/sources.txt`. Only `HEADER_SOURCES` in
`generate_headers.py` has to learn the new file.

### Re-running the build script with nothing changed must be a no-op

`build_develop.bash` / `.bat` re-run `cmake -B build` on every invocation, so
the whole configure step executes every time. The invariant that keeps
incremental builds cheap is that configure must not **touch** a file the build
reads unless its content actually changed — and `file(WRITE)` rewrites
unconditionally, giving the file a fresh mtime and rebuilding everything
downstream of it. Write generated files with `ss_write_if_different()`
(`SsOptions.cmake`) instead. It is what `ss_embed_file()`, `ss_cjk_faces()` and
the SPIR-V `blobs.txt` list files use.

Check it after touching anything under `cmake/`: run the build script twice and
the second run may recheck file lists and run source checks, but must not
compile sources or shaders, embed shader packs or relink binaries. A change
only to the reported version should compile just the version definition
and relink its consumers.

Two failure modes look identical from the outside — a full rebuild on an
unedited tree — so `ninja -C build -d explain` is the tool that tells them
apart:

- `output ... older than most recent input <file>` — a configure-time write
  that should have gone through `ss_write_if_different()`.
- `stored deps info out of date for ...`, on *every* object, with a
  `ninja: warning: premature end of file; recovering` near the top — a corrupt
  `<build dir>/.ninja_deps`. Ninja's recovery truncates the log but not past the bad
  record, so the log never heals on its own: each build's header dependencies
  are discarded when the next build loads it back. The build scripts detect
  this and repair it with `ninja -t recompact`; by hand,
  `cmake --build <build dir> -- -t recompact` (or just delete its `.ninja_deps`).
