# The native application: one `spirula` executable holding every tool this
# build has (see src/app/Tools.h), dispatching on its first argument.
#
# One file instead of five is easier to install and to put on a PATH, and it is
# what lets the GUI run a reconstruction as a child process without a sibling
# binary having to be found next to it -- it re-runs itself. Nothing is shared
# between the tools at run time: each entry point is what used to be its own
# `main`, and a build with the GUI off produces a command-line binary that
# needs neither a display nor GL.
#
# SS_SEPARATE_TOOLS additionally builds the old one-executable-per-tool
# layout. Worth having for spirula-sfm in particular: on its own it does not
# link the engine, so it stays a small, portable binary.
#
# Backend-agnostic: whichever backend module ran first left the engine to link
# in SS_APP_LIBS. Two exceptions: the mesh tool is CUDA-only (the Vulkan
# backend stubs the meshing kernels), and the SfM tool is Vulkan-only.
#
# Dataset parsing, miniz and the embedded web viewer live in the engine
# library (cmake/sources.txt), so every app target shares one build of them --
# there are no source groups to list here.

# ---------------------------------------------------------------------------
# ss_configure_app(<target>)
#
# The settings every app target needs: include paths, the engine libraries,
# host flags.
# ---------------------------------------------------------------------------
function(ss_configure_app target)
    target_include_directories(${target} PRIVATE
        ${SS_SRC}
        ${SS_SRC}/external/apriltag
        ${CMAKE_BINARY_DIR}      # app_generated/*.h
        ${CUDAToolkit_INCLUDE_DIRS}
    )
    target_link_libraries(${target} PRIVATE ${SS_APP_LIBS})
    target_compile_options(${target} PRIVATE
        $<$<COMPILE_LANGUAGE:CXX>:${SPLAT_CXX_FLAGS}>
    )
    set_property(TARGET ${target} PROPERTY CXX_STANDARD 17)

    # Sibling libraries first, in each linker's own spelling -- $ORIGIN is a
    # Linux-ism the Mach-O loader does not read.
    if(APPLE)
        set_property(TARGET ${target} PROPERTY BUILD_RPATH "@loader_path")
    else()
        set_property(TARGET ${target} PROPERTY BUILD_RPATH "$ORIGIN")
    endif()
endfunction()

# ---------------------------------------------------------------------------
# ss_dense -- the dense point cloud's host core (src/dense/), for every app and
# test. Kept out of the engine library: it builds on sfm/'s header-only
# geometry and roma/'s option types, which the trainer must not reach.
# ---------------------------------------------------------------------------
file(GLOB SS_DENSE_SOURCES CONFIGURE_DEPENDS ${SS_SRC}/dense/*.cpp)
add_library(ss_dense STATIC ${SS_DENSE_SOURCES})
target_include_directories(ss_dense PRIVATE ${SS_SRC} ${CMAKE_BINARY_DIR} ${CUDAToolkit_INCLUDE_DIRS})
target_link_libraries(ss_dense PUBLIC ${SS_APP_LIBS})
target_compile_options(ss_dense PRIVATE $<$<COMPILE_LANGUAGE:CXX>:${SPLAT_CXX_FLAGS}>)
set_property(TARGET ss_dense PROPERTY CXX_STANDARD 17)
set(SS_APP_LIBS ss_dense ${SS_APP_LIBS})

# The one copy of Subprocess.cpp for every target that links this.
add_library(ss_inference_worker STATIC
    ${SS_SRC}/app/InferenceWorker.cpp
    ${SS_SRC}/app/gui/Subprocess.cpp)
target_include_directories(ss_inference_worker PRIVATE ${SS_SRC})
target_compile_options(ss_inference_worker PRIVATE $<$<COMPILE_LANGUAGE:CXX>:${SPLAT_CXX_FLAGS}>)
target_link_libraries(ss_inference_worker PUBLIC Threads::Threads)
set_property(TARGET ss_inference_worker PROPERTY CXX_STANDARD 17)
set(SS_APP_LIBS ss_inference_worker ${SS_APP_LIBS})

# ---------------------------------------------------------------------------
# Which tools this build has
#
# Each block appends the tool's sources, the macro that declares its entry
# point (src/app/Tools.h), and whatever it links. The lists are then used twice:
# once for the combined `spirula`, and once per tool if SS_SEPARATE_TOOLS is
# on.
# ---------------------------------------------------------------------------
set(SS_TOOL_SOURCES "")
set(SS_TOOL_DEFS "")
set(SS_TOOL_LIBS "")

# What every app target has: the static frame stencil, and the two files
# src/app/Main.cpp needs to arm the crash handler for every subcommand --
# including the ones the GUI spawns.
list(APPEND SS_TOOL_SOURCES
     ${SS_SRC}/app/CubeLut.cpp
     ${SS_SRC}/app/LogLuts.cpp
     ${SS_SRC}/app/FrameMask.cpp
     ${SS_SRC}/app/SphereLenses.cpp
     ${SS_SRC}/app/FrameMaskSvg.cpp
     ${SS_SRC}/app/FrameLook.cpp
     ${SS_SRC}/app/FrameMotion.cpp
     ${SS_SRC}/app/FrameSharpness.cpp
     ${SS_SRC}/app/Pano360.cpp
     ${SS_SRC}/app/AppPaths.cpp
     ${SS_SRC}/app/CpuThreads.cpp
     ${SS_SRC}/app/RunLog.cpp
     ${SS_SRC}/app/CrashLog.cpp
     ${SS_SRC}/app/VulkanLayers.cpp
     ${SS_SRC}/app/OwnWeights.cpp)
if(WIN32)
    list(APPEND SS_TOOL_LIBS dbghelp)   # CrashLog.cpp's stack walk
endif()

# Localization settings every app target gets. SS_DEFAULT_LANG is an
# identifier, not a string: src/i18n/Locale.h spells it `Lang::SS_DEFAULT_LANG`,
# so a value that is not a language fails to compile instead of quietly
# falling back to English.
set(SS_I18N_DEFS SS_DEFAULT_LANG=${SS_DEFAULT_LANG})
if(SS_FONT_CJK STREQUAL "none")
    list(APPEND SS_I18N_DEFS SS_FONT_CJK_NONE=1)
endif()

# ---- trainer: no Python at runtime ----
list(APPEND SS_TOOL_SOURCES ${SS_SRC}/app/cli/main.cpp)
list(APPEND SS_TOOL_DEFS SS_TOOL_TRAIN=1)

# ---- scene partitioning: split a dataset for training in parts, merge back ----
# Host-only over the parsers and the splat PLY reader, so every build has it.
list(APPEND SS_TOOL_SOURCES ${SS_SRC}/app/cli/partition_main.cpp)
list(APPEND SS_TOOL_DEFS SS_TOOL_PARTITION=1)
list(APPEND SS_TOOL_SOURCES ${SS_SRC}/app/cli/dense_main.cpp)
list(APPEND SS_TOOL_DEFS SS_TOOL_DENSE=1)

# ---- mesh extraction ----
# Both backends: the host side is portable (mesh/OccupancyEvaluator.cpp) and
# each has kernels (mesh/Meshing.cu, backend/vulkan/kernels/Meshing.cpp).
list(APPEND SS_TOOL_SOURCES ${SS_SRC}/app/cli/mesh_main.cpp
     ${SS_SRC}/app/MeshPreviewFile.cpp ${SS_SRC}/app/MeshPreviewBudget.cpp)
list(APPEND SS_TOOL_DEFS SS_TOOL_MESH=1)

# ---- a dataset from an E57 laser scan: host only, both backends ----
list(APPEND SS_TOOL_SOURCES
     ${SS_SRC}/app/cli/e57_main.cpp
     ${SS_SRC}/app/cli/lidar_main.cpp
     ${SS_SRC}/app/E57Dataset.cpp
     ${SS_SRC}/app/LidarAlign.cpp
     ${SS_SRC}/app/LidarDataset.cpp
     ${SS_SRC}/app/AlignLive.cpp
     ${SS_SRC}/app/AlignRecorder.cpp
     ${SS_SRC}/app/ScanDepth.cpp
     ${SS_SRC}/app/DepthPng.cpp)
list(APPEND SS_TOOL_DEFS SS_TOOL_E57=1)

# ---- what a ROS bag holds: host only, both backends ----
list(APPEND SS_TOOL_SOURCES ${SS_SRC}/app/cli/rosbag_main.cpp)
list(APPEND SS_TOOL_DEFS SS_TOOL_ROSBAG=1)

# ---- fiducial marker tool: detect, align, crop ----
list(APPEND SS_TOOL_SOURCES ${SS_SRC}/app/cli/marker_main.cpp)
list(APPEND SS_TOOL_DEFS SS_TOOL_MARKER=1)

# ---- model export to other splat formats: host only ----
list(APPEND SS_TOOL_SOURCES ${SS_SRC}/app/cli/export_main.cpp)
list(APPEND SS_TOOL_DEFS SS_TOOL_EXPORT=1)

if(SS_BUILD_SFM)
    # ---- structure from motion ----
    # The SfM module carries its own Vulkan context and SPIR-V and shares
    # nothing with the training engine.
    list(APPEND SS_TOOL_SOURCES
         ${SS_SRC}/app/cli/sfm_main.cpp
         ${SS_SRC}/app/cli/sfm_ba.cpp
         ${SS_SRC}/app/BagLidar.cpp
         ${SS_SRC}/app/BagRig.cpp
         ${SS_SRC}/app/TrackFile.cpp)
    list(APPEND SS_TOOL_DEFS SS_TOOL_SFM=1)
    list(APPEND SS_TOOL_LIBS ss_sfm)
endif()

if(SS_BUILD_SAM)
    # The masking loop both `sam track` and the dataset screen run, and the
    # `sam --mask-worker` child it can hand frames to.
    add_library(ss_mask_worker STATIC ${SS_SRC}/app/MaskWorker.cpp ${SS_SRC}/app/MaskFrames.cpp
                ${SS_SRC}/app/DepthPng.cpp)
    target_include_directories(ss_mask_worker PRIVATE ${SS_SRC} ${CMAKE_BINARY_DIR})
    target_compile_options(ss_mask_worker PRIVATE $<$<COMPILE_LANGUAGE:CXX>:${SPLAT_CXX_FLAGS}>)
    target_link_libraries(ss_mask_worker PUBLIC ss_sam ss_inference_worker ss_i18n)
    set_property(TARGET ss_mask_worker PROPERTY CXX_STANDARD 17)
    add_executable(mask_worker_parity_test
        ${SS_SRC}/app/tests/mask_worker_parity_test.cpp
        ${SS_SRC}/app/FrameLook.cpp)
    ss_configure_app(mask_worker_parity_test)
    target_link_libraries(mask_worker_parity_test PRIVATE ss_mask_worker)
    add_test(NAME mask_worker_manifest_test COMMAND mask_worker_parity_test --manifest-check)
    set_tests_properties(mask_worker_manifest_test PROPERTIES LABELS "cpu;headless" TIMEOUT 30)
    # ---- segmentation / frame extraction ----
    # Frame extraction decodes with ffmpeg when the in-process decoder is not
    # built or the device has no video queue (app/FrameDecode.h).
    list(APPEND SS_TOOL_SOURCES
         ${SS_SRC}/app/cli/sam_main.cpp
         ${SS_SRC}/app/cli/sam_extract.cpp
         ${SS_SRC}/app/FrameExtract.cpp
         ${SS_SRC}/app/BagDecode.cpp
         ${SS_SRC}/app/FrameDecodeFfmpeg.cpp
         ${SS_SRC}/app/FfmpegVideo.cpp
         ${SS_SRC}/app/Pano360Probe.cpp)
    list(APPEND SS_TOOL_DEFS SS_TOOL_SAM=1 SS_HAVE_BLUR_GPU=1 SS_HAVE_SCAN_GPU=1)
    if(SS_BUILD_SFM)
        list(APPEND SS_TOOL_SOURCES ${SS_SRC}/app/FrameTrack.cpp)
    endif()
    list(APPEND SS_TOOL_LIBS ss_mask_worker ss_sam ss_blur ss_scandepth)
    # ss_mask_worker archives DepthPng.cpp, which the e57 tool also needs.
    list(REMOVE_ITEM SS_TOOL_SOURCES ${SS_SRC}/app/DepthPng.cpp)
    if(SS_ENABLE_PATENTED)
        list(APPEND SS_TOOL_SOURCES ${SS_SRC}/app/FrameDecodeVulkan.cpp)
        list(APPEND SS_TOOL_LIBS ss_video)
        # ---- video encoding: what the GUI's render mode pipes frames into ----
        list(APPEND SS_TOOL_SOURCES ${SS_SRC}/app/cli/encode_main.cpp)
        list(APPEND SS_TOOL_DEFS SS_TOOL_ENCODE=1)
    endif()

    # ---- monocular depth and normals ----
    # Rides on SS_BUILD_SAM because that is what builds the inference layer;
    # the dataset side is the engine's parsers, which every app target has.
    list(APPEND SS_TOOL_SOURCES
         ${SS_SRC}/app/cli/geometry_main.cpp
         ${SS_SRC}/app/GeometryModel.cpp
         ${SS_SRC}/app/GeometryWarp.cpp)
    list(APPEND SS_TOOL_DEFS SS_TOOL_GEOMETRY=1)
    list(APPEND SS_TOOL_SOURCES ${SS_SRC}/app/DenseProcessing.cpp)
    list(APPEND SS_TOOL_DEFS SS_HAVE_ROMA=1)
    list(APPEND SS_TOOL_LIBS ss_metric3d ss_moge ss_marigold ss_ssnet ss_roma)

    # ---- LPIPS in the eval pass, installed into TrainerCore by Main.cpp ----
    list(APPEND SS_TOOL_SOURCES ${SS_SRC}/app/EvalLpips.cpp)
    list(APPEND SS_TOOL_DEFS SS_HAVE_LPIPS=1)
    list(APPEND SS_TOOL_LIBS ss_lpips)
endif()

# ---------------------------------------------------------------------------
# spirula-gui -- optional, off by default. Dear ImGui + GLFW + OpenGL 3
# (imgui's embedded GL loader; no GLEW/GLAD). Dependencies are fetched at
# configure time via FetchContent and built statically, so the only system
# requirements are OpenGL dev headers (Linux: libgl1-mesa-dev + xorg-dev for
# GLFW; Windows/macOS: nothing extra).
# ---------------------------------------------------------------------------
if(SS_BUILD_GUI)
    include(FetchContent)

    set(GLFW_BUILD_DOCS     OFF CACHE BOOL "" FORCE)
    set(GLFW_BUILD_TESTS    OFF CACHE BOOL "" FORCE)
    set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(GLFW_INSTALL        OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(glfw
        GIT_REPOSITORY https://github.com/glfw/glfw.git
        GIT_TAG        3.5.1
        GIT_SHALLOW    TRUE
        # Wayland crashed in the cursor timer when the seat lost its pointer.
        PATCH_COMMAND  ${CMAKE_COMMAND} -DSS_GIT=${GIT_EXECUTABLE}
                       -DSS_PATCH=${SS_ROOT}/cmake/patches/glfw-wayland-pointer-removal.patch
                       -P ${SS_ROOT}/cmake/ApplyPatch.cmake)
    FetchContent_Declare(imgui
        GIT_REPOSITORY https://github.com/ocornut/imgui.git
        GIT_TAG        v1.92.8
        GIT_SHALLOW    TRUE)
    FetchContent_MakeAvailable(glfw imgui)
    # glfw brings its own CMakeLists and CMAKE_BUILD_TYPE is empty, so its C
    # sources would build at -O0 like everything else that is not told.
    target_compile_options(glfw PRIVATE
        $<$<COMPILE_LANGUAGE:C>:${SPLAT_C_FLAGS}>)

    find_package(OpenGL REQUIRED)

    # imgui ships no CMakeLists; build the core + glfw/gl3 backends +
    # std::string InputText helper as a small static lib.
    add_library(imgui_glfw STATIC
        ${imgui_SOURCE_DIR}/imgui.cpp
        ${imgui_SOURCE_DIR}/imgui_draw.cpp
        ${imgui_SOURCE_DIR}/imgui_tables.cpp
        ${imgui_SOURCE_DIR}/imgui_widgets.cpp
        ${imgui_SOURCE_DIR}/backends/imgui_impl_glfw.cpp
        ${imgui_SOURCE_DIR}/backends/imgui_impl_opengl3.cpp
        ${imgui_SOURCE_DIR}/misc/cpp/imgui_stdlib.cpp
    )
    target_compile_options(imgui_glfw PRIVATE
        $<$<COMPILE_LANGUAGE:CXX>:${SPLAT_CXX_FLAGS}>)
    # The item hooks src/app/gui/Automation.cpp implements: one never-taken
    # branch per widget until it arms them. Not an option -- imgui references
    # the hooks once this is on, so a build without Automation.cpp would fail.
    target_compile_definitions(imgui_glfw PUBLIC IMGUI_ENABLE_TEST_ENGINE)
    target_include_directories(imgui_glfw PUBLIC
        ${imgui_SOURCE_DIR}
        ${imgui_SOURCE_DIR}/backends
        ${imgui_SOURCE_DIR}/misc/cpp
    )
    target_link_libraries(imgui_glfw PUBLIC glfw)
    set_property(TARGET imgui_glfw PROPERTY CXX_STANDARD 17)

    # ---- fonts (src/app/gui/Fonts.h, docs/i18n.md) ----
    #
    # The Latin/Cyrillic face IS embedded: at 59 KB it costs nothing, and
    # without it the built-in ImGui font renders German, French, Turkish and
    # Russian as boxes -- which was true of this GUI before localization was
    # ever on the table. ss_cjk_faces() below embeds the four CJK subsets on
    # the same reasoning, at 422 KB for all of them. Rebuild all five with
    # tools/make_ui_font.py.
    ss_embed_file(
        ${SS_ROOT}/assets/fonts/SpirulaUI-Regular.ttf
        ${CMAKE_BINARY_DIR}/app_generated/ui_font.h
        UiFont)
    ss_embed_file(
        ${SS_ROOT}/assets/fonts/SpirulaUI-Semibold.ttf
        ${CMAKE_BINARY_DIR}/app_generated/ui_font_bold.h
        UiFontBold)
    ss_embed_file(
        ${SS_ROOT}/assets/fonts/SpirulaMono-Regular.ttf
        ${CMAKE_BINARY_DIR}/app_generated/ui_font_mono.h
        UiFontMono)
    ss_cjk_faces()

    # The window icon X11 wants handed to it (GuiMain.cpp) and the one the
    # desktop entry points at (DesktopEntry.cpp). Windows gets its from app.rc
    # below and macOS from the bundle, so this is the small one.
    ss_embed_file(
        ${SS_ROOT}/assets/icon_128.png
        ${CMAKE_BINARY_DIR}/app_generated/app_icon.h
        AppIcon)

    # The home screen's masthead.
    ss_embed_file(
        ${SS_ROOT}/assets/banner.png
        ${CMAKE_BINARY_DIR}/app_generated/app_banner.h
        AppBanner)

    # The other designs Settings > Icon & Banner offers beside those two,
    # rendered by tools/make_icon.py --theme. Comment a line out to leave
    # that design out of the build.
    ss_embed_artwork(${CMAKE_BINARY_DIR}/app_generated/app_artwork.h
        pearls
        quilling
        stairwell
        specimen
        paperweight
        abyss
        galaxy
        beach
        armillary
        ribbon
        neon
        engraving
        jetty
    )

    ss_embed_file(${SS_ROOT}/viewer/js/shaders.js
        ${CMAKE_BINARY_DIR}/app_generated/splat_shaders.h SplatShaders)

    file(GLOB SS_GUI_SOURCES CONFIGURE_DEPENDS
        ${SS_SRC}/app/gui/*.cpp ${SS_SRC}/app/gui/edit/*.cpp
        ${SS_SRC}/app/gui/render/*.cpp ${SS_SRC}/app/gui/mask/*.cpp)
    list(REMOVE_ITEM SS_GUI_SOURCES ${SS_SRC}/app/gui/Subprocess.cpp)
    list(APPEND SS_TOOL_SOURCES ${SS_GUI_SOURCES} ${SS_SRC}/app/FfmpegVideo.cpp
         ${SS_SRC}/app/Pano360Probe.cpp)
    list(APPEND SS_TOOL_DEFS SS_TOOL_GUI=1)
    list(APPEND SS_TOOL_LIBS imgui_glfw OpenGL::GL)

    # The desktop's own file picker (src/app/gui/NativeDialog.h). Windows and
    # macOS need the platform toolkit for it; Linux spawns zenity/kdialog and
    # links nothing.
    if(WIN32)
        list(APPEND SS_TOOL_LIBS ole32 uuid shell32)
    elseif(APPLE)
        # Deliberately no enable_language(OBJCXX): CMake would then hand every
        # .m in the build to clang as Objective-C++, and GLFW's whole Cocoa
        # layer is .m. Left disabled, a .mm compiles as CXX, and clang reads
        # the extension the same way -- which is all this one file needs.
        set_source_files_properties(${SS_SRC}/app/gui/NativeDialogMac.mm
            PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
        list(APPEND SS_TOOL_SOURCES ${SS_SRC}/app/gui/NativeDialogMac.mm)
        list(APPEND SS_TOOL_LIBS "-framework AppKit")
        find_library(SS_UNIFORM_TYPE_IDENTIFIERS UniformTypeIdentifiers)
        if(SS_UNIFORM_TYPE_IDENTIFIERS)
            list(APPEND SS_TOOL_LIBS "-weak_framework UniformTypeIdentifiers")
        endif()
    endif()

    # In-process segmentation and, with SS_ENABLE_PATENTED, video decoding.
    # Without them the GUI masks only fixed areas of the frame and decodes with
    # ffmpeg, and says so rather than failing at run time.
    if(SS_BUILD_SAM)
        list(APPEND SS_TOOL_DEFS SS_BUILD_SAM=1)
        if(SS_ENABLE_PATENTED)
            list(APPEND SS_TOOL_SOURCES ${SS_SRC}/app/FrameDecodeVulkan.cpp)
        endif()
    endif()
endif()

# ---------------------------------------------------------------------------
# spirula -- the executable
# ---------------------------------------------------------------------------
# The licence texts --licenses prints, and the weights files gui.conf remembers.
list(APPEND SS_TOOL_LIBS ss_license)
# The frame extraction and ffmpeg files are claimed by both the segmentation
# tool and the GUI.
list(REMOVE_DUPLICATES SS_TOOL_SOURCES)
list(REMOVE_DUPLICATES SS_TOOL_LIBS)

# app.rc is the icon Explorer and the taskbar draw; utf8.manifest makes the
# PROCESS code page UTF-8, so the -A Win32 calls, the CRT, argv and getenv
# agree with "/utf-8". A source, not /MANIFESTINPUT: CMake runs mt.exe too.
if(WIN32)
    enable_language(RC)
    list(APPEND SS_TOOL_SOURCES ${SS_SRC}/app/app.rc
                                ${SS_SRC}/app/utf8.manifest)
endif()

# A version change recompiles only this source, shared by all consumers.
add_library(ss_version STATIC ${SS_SRC}/app/Version.cpp)
set_property(SOURCE ${SS_SRC}/app/Version.cpp PROPERTY
    COMPILE_DEFINITIONS "SS_VERSION=\"${SS_VERSION}\"")
target_include_directories(ss_version PRIVATE ${SS_SRC})
target_compile_options(ss_version PRIVATE $<$<COMPILE_LANGUAGE:CXX>:${SPLAT_CXX_FLAGS}>)
set_property(TARGET ss_version PROPERTY CXX_STANDARD 17)

add_executable(spirula ${SS_SRC}/app/Main.cpp ${SS_TOOL_SOURCES})
ss_configure_app(spirula)
target_link_libraries(spirula PRIVATE ${SS_TOOL_LIBS} ss_version)
target_compile_definitions(spirula PRIVATE ${SS_TOOL_DEFS} ${SS_I18N_DEFS})
if(WIN32)
    target_link_libraries(spirula PRIVATE ws2_32)
endif()

# A regional build ships its face beside the executable; Fonts.cpp looks
# in <exe dir>/fonts before the cache directory.
if(SS_BUILD_GUI AND NOT SS_FONT_CJK MATCHES "^(fetch|none)$")
    add_custom_command(TARGET spirula POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_directory
                ${CMAKE_BINARY_DIR}/fonts
                $<TARGET_FILE_DIR:spirula>/fonts
        COMMENT "Bundling CJK font(s) for SS_FONT_CJK=${SS_FONT_CJK}")
endif()

# ---- the standalone CLI tools, on request ----
# Only these two: built alone they skip ss_configure_app() and so never link
# the training engine -- 24 MB against the combined binary's 61 MB.
if(SS_SEPARATE_TOOLS)
    function(ss_tool_exe name sources defs libs)
        if(WIN32)
            list(APPEND sources ${SS_SRC}/app/utf8.manifest)
            list(APPEND libs dbghelp)
        endif()
        # ss_i18n is linked explicitly: these targets deliberately do not
        # link the engine library, and Main.cpp's `--lang` handling needs
        # it. It is a leaf (cmake/SsI18n.cmake), so this costs nothing.
        add_executable(${name} ${SS_SRC}/app/Main.cpp ${SS_SRC}/app/AppPaths.cpp
                       ${SS_SRC}/app/CpuThreads.cpp
                       ${SS_SRC}/app/CrashLog.cpp ${SS_SRC}/app/VulkanLayers.cpp
                       ${SS_SRC}/app/OwnWeights.cpp ${sources})
        target_include_directories(${name} PRIVATE ${SS_SRC} ${CMAKE_BINARY_DIR})
        target_link_libraries(${name} PRIVATE ${libs} ss_i18n ss_license ss_version ${CMAKE_DL_LIBS})
        target_compile_definitions(${name} PRIVATE ${defs} ${SS_I18N_DEFS})
        target_compile_options(${name} PRIVATE
            $<$<COMPILE_LANGUAGE:CXX>:${SPLAT_CXX_FLAGS}>)
        set_property(TARGET ${name} PROPERTY CXX_STANDARD 17)
    endfunction()

    if(SS_BUILD_SFM)
        ss_tool_exe(spirula-sfm
            "${SS_SRC}/app/cli/sfm_main.cpp;${SS_SRC}/app/cli/sfm_ba.cpp;${SS_SRC}/app/RunReport.cpp"
            "SS_TOOL_SFM=1" "ss_sfm;ss_inference_worker")
    endif()
    if(SS_BUILD_SAM)
        _ss_expand_section(rosbag _rosbag_src)
        set(_sam_src ${SS_SRC}/app/cli/sam_main.cpp ${SS_SRC}/app/CubeLut.cpp
                     ${SS_SRC}/app/LogLuts.cpp
                     ${SS_SRC}/app/FrameMask.cpp
                     ${SS_SRC}/app/SphereLenses.cpp
                     ${SS_SRC}/app/FrameMaskSvg.cpp
                     ${SS_SRC}/app/FrameLook.cpp ${SS_SRC}/app/FrameMotion.cpp
                     ${SS_SRC}/app/FrameSharpness.cpp ${SS_SRC}/app/Pano360.cpp
                     ${SS_SRC}/app/cli/sam_extract.cpp ${SS_SRC}/app/FrameExtract.cpp
                     ${SS_SRC}/app/BagDecode.cpp
                     ${SS_SRC}/app/FrameDecodeFfmpeg.cpp ${SS_SRC}/app/FfmpegVideo.cpp
                     ${SS_SRC}/app/Pano360Probe.cpp ${_rosbag_src})
        set(_sam_lib ss_mask_worker ss_sam ss_blur ss_license)
        if(SS_ENABLE_PATENTED)
            list(APPEND _sam_src ${SS_SRC}/app/FrameDecodeVulkan.cpp)
            list(APPEND _sam_lib ss_video)
        endif()
        ss_tool_exe(spirula-sam "${_sam_src}" "SS_TOOL_SAM=1;SS_HAVE_BLUR_GPU=1" "${_sam_lib}")
    endif()
endif()

# ---------------------------------------------------------------------------
# Host-side tests for src/core/, src/data/ and src/mesh/. Backend-agnostic --
# both builds get them, and they link the engine library, which is where those
# .cpp live.
# ---------------------------------------------------------------------------
file(GLOB SS_CORE_TESTS CONFIGURE_DEPENDS
     ${SS_SRC}/core/tests/*.cpp ${SS_SRC}/data/tests/*.cpp
     ${SS_SRC}/dense/tests/*.cpp
     ${SS_SRC}/mesh/tests/*.cpp)
foreach(test_src ${SS_CORE_TESTS})
    get_filename_component(test_name ${test_src} NAME_WE)
    add_executable(${test_name} ${test_src})
    ss_configure_app(${test_name})
endforeach()

add_test(NAME rosbag_test COMMAND rosbag_test)
set_tests_properties(rosbag_test PROPERTIES LABELS "cpu;headless" TIMEOUT 60)
add_test(NAME cloud_registration_test COMMAND cloud_registration_test)
set_tests_properties(cloud_registration_test PROPERTIES LABELS "cpu;headless" TIMEOUT 120)
add_test(NAME security_colmap_binary_extent COMMAND security_colmap_binary_extent)
set_tests_properties(security_colmap_binary_extent PROPERTIES LABELS "cpu;headless" TIMEOUT 15)
add_test(NAME security_ply_header COMMAND security_ply_header)
set_tests_properties(security_ply_header PROPERTIES LABELS "cpu;headless" TIMEOUT 15)
add_test(NAME security_scene_bounds COMMAND security_scene_bounds)
set_tests_properties(security_scene_bounds PROPERTIES LABELS "cpu;headless" TIMEOUT 15)
add_test(NAME splat_formats_test COMMAND splat_formats_test)
set_tests_properties(splat_formats_test PROPERTIES LABELS "cpu;headless" TIMEOUT 300)
add_test(NAME mesh_format_roundtrip COMMAND mesh_format_roundtrip)
set_tests_properties(mesh_format_roundtrip PROPERTIES LABELS "cpu;headless" TIMEOUT 60)

# Optional independent codec for tests; the application has no WebP dependency.
find_path(SS_TEST_WEBP_INCLUDE_DIR webp/decode.h)
find_library(SS_TEST_WEBP_LIBRARY NAMES webp)
if(SS_TEST_WEBP_INCLUDE_DIR AND SS_TEST_WEBP_LIBRARY)
    target_include_directories(webp_writer_test PRIVATE ${SS_TEST_WEBP_INCLUDE_DIR})
    target_link_libraries(webp_writer_test PRIVATE ${SS_TEST_WEBP_LIBRARY})
    target_compile_definitions(webp_writer_test PRIVATE SS_TEST_WEBP_DECODER=1)
    target_include_directories(webp_reader_test PRIVATE ${SS_TEST_WEBP_INCLUDE_DIR})
    target_link_libraries(webp_reader_test PRIVATE ${SS_TEST_WEBP_LIBRARY})
    target_compile_definitions(webp_reader_test PRIVATE SS_TEST_WEBP_ENCODER=1)
endif()

option(SS_SOG_TEST_HOOKS "Count SOG texture decodes in splat_formats_test" OFF)
if(SS_SOG_TEST_HOOKS)
    set_property(SOURCE ${SS_SRC}/checkpoint/SplatSog.cpp APPEND PROPERTY COMPILE_DEFINITIONS SS_SOG_TEST_HOOKS=1)
    target_compile_definitions(splat_formats_test PRIVATE SS_SOG_TEST_HOOKS=1)
endif()

if(SS_BUILD_SAM)
    add_executable(dense_camera_test
        ${SS_SRC}/app/tests/dense_camera_test.cpp
        ${SS_SRC}/app/GeometryWarp.cpp)
    ss_configure_app(dense_camera_test)
    target_link_libraries(dense_camera_test PRIVATE ss_nn)
    add_executable(geometry_model_budget_test
        ${SS_SRC}/app/tests/geometry_model_budget_test.cpp
        ${SS_SRC}/app/GeometryModel.cpp
        ${SS_SRC}/app/GeometryWarp.cpp)
    ss_configure_app(geometry_model_budget_test)
    target_link_libraries(geometry_model_budget_test PRIVATE ss_moge ss_metric3d ss_marigold
                                                              ss_ssnet)
endif()

# .cube parsing and the tetrahedral map: a wrong colour is silent too.
add_executable(cube_lut_test
    ${SS_SRC}/app/tests/cube_lut_test.cpp
    ${SS_SRC}/app/CubeLut.cpp
    ${SS_SRC}/app/LogLuts.cpp)
ss_configure_app(cube_lut_test)

add_executable(mesh_preview_test
    ${SS_SRC}/app/tests/mesh_preview_test.cpp
    ${SS_SRC}/app/MeshPreviewBudget.cpp
    ${SS_SRC}/app/MeshPreviewFile.cpp)
ss_configure_app(mesh_preview_test)

# The PPISP exposure the luminance-matched background reads: no device.
add_executable(background_luma_test ${SS_SRC}/engine/tests/background_luma_test.cpp)
ss_configure_app(background_luma_test)
add_test(NAME background_luma_test COMMAND background_luma_test)

# The frame plan: no device, no GUI, and a wrong answer is silent.
add_executable(frame_motion_test
    ${SS_SRC}/app/tests/frame_motion_test.cpp
    ${SS_SRC}/app/FrameMotion.cpp
    ${SS_SRC}/app/Pano360.cpp)
ss_configure_app(frame_motion_test)

# Which chosen frames are left out, and the blur measure behind it: no device.
add_executable(frame_pick_test
    ${SS_SRC}/app/tests/frame_pick_test.cpp
    ${SS_SRC}/app/FrameSharpness.cpp)
ss_configure_app(frame_pick_test)

# The ffmpeg `select` an adaptive plan becomes, against the clock: no device.
add_executable(frame_clock_test ${SS_SRC}/app/tests/frame_clock_test.cpp)
ss_configure_app(frame_clock_test)
add_test(NAME frame_clock_test COMMAND frame_clock_test)

add_executable(cursor_zoom_test ${SS_SRC}/app/gui/tests/cursor_zoom_test.cpp)
ss_configure_app(cursor_zoom_test)
add_test(NAME cursor_zoom_test COMMAND cursor_zoom_test)

add_executable(render_worker_stop_test ${SS_SRC}/app/tests/render_worker_stop_test.cpp)
ss_configure_app(render_worker_stop_test)
add_test(NAME render_worker_stop_test COMMAND render_worker_stop_test)
set_tests_properties(render_worker_stop_test PROPERTIES TIMEOUT 15)

add_executable(frame_sink_cancel_test
    ${SS_SRC}/app/tests/frame_sink_cancel_test.cpp
    ${SS_SRC}/app/gui/render/FrameSink.cpp
    ${SS_SRC}/app/gui/render/GifWriter.cpp)
ss_configure_app(frame_sink_cancel_test)
add_test(NAME frame_sink_cancel_test COMMAND frame_sink_cancel_test)
set_tests_properties(frame_sink_cancel_test PROPERTIES TIMEOUT 40)

# "Run name" wildcards against the folder names they expand to.
add_executable(run_name_test ${SS_SRC}/app/tests/run_name_test.cpp)
ss_configure_app(run_name_test)
add_test(NAME run_name_test COMMAND run_name_test)

# Where the CPU thread limit comes from, and the counts it holds.
add_executable(cpu_threads_test
    ${SS_SRC}/app/tests/cpu_threads_test.cpp
    ${SS_SRC}/app/CpuThreads.cpp)
ss_configure_app(cpu_threads_test)
target_link_libraries(cpu_threads_test PRIVATE ss_license ss_i18n)
add_test(NAME cpu_threads_test COMMAND cpu_threads_test)

add_executable(model_download_test
    ${SS_SRC}/app/tests/model_download_test.cpp
    ${SS_SRC}/app/gui/ModelCache.cpp
    ${SS_SRC}/app/gui/ProgressClock.cpp
    ${SS_SRC}/app/AppPaths.cpp
    ${SS_SRC}/app/OwnWeights.cpp)
ss_configure_app(model_download_test)
target_link_libraries(model_download_test PRIVATE ss_license)

add_test(NAME checkpoint_adapt_stream_test COMMAND checkpoint_adapt_stream_test)
set_tests_properties(checkpoint_adapt_stream_test PROPERTIES
    LABELS "cpu;headless" TIMEOUT 30)

if(TARGET security_weight_bounds)
    add_test(NAME security_weight_bounds COMMAND security_weight_bounds)
    set_tests_properties(security_weight_bounds PROPERTIES LABELS "cpu;headless" TIMEOUT 30)
endif()

add_executable(subprocess_lifecycle_test
    ${SS_SRC}/app/gui/tests/subprocess_lifecycle_test.cpp
    ${SS_SRC}/app/gui/Subprocess.cpp)
target_include_directories(subprocess_lifecycle_test PRIVATE ${SS_SRC})
target_link_libraries(subprocess_lifecycle_test PRIVATE Threads::Threads)
set_property(TARGET subprocess_lifecycle_test PROPERTY CXX_STANDARD 17)
target_compile_options(subprocess_lifecycle_test PRIVATE
    $<$<COMPILE_LANGUAGE:CXX>:${SPLAT_CXX_FLAGS}>)
enable_testing()
add_test(NAME security_exr_offset_table_budget COMMAND security_exr_offset_table_budget)
set_tests_properties(security_exr_offset_table_budget PROPERTIES LABELS "cpu;headless" TIMEOUT 15)

add_test(NAME data_manager_validation_test COMMAND data_manager_validation_test)
set_tests_properties(data_manager_validation_test PROPERTIES
    LABELS "cpu;headless" TIMEOUT 15)

# Frame names in a crash report. POSIX: the Windows walk is separate code.
if(NOT WIN32)
    add_executable(crash_log_test
        ${SS_SRC}/app/tests/crash_log_test.cpp
        ${SS_SRC}/app/CrashLog.cpp)
    target_include_directories(crash_log_test PRIVATE ${SS_SRC} ${CMAKE_BINARY_DIR})
    target_link_libraries(crash_log_test PRIVATE ss_i18n ss_version Threads::Threads ${CMAKE_DL_LIBS})
    target_compile_definitions(crash_log_test PRIVATE ${SS_I18N_DEFS})
    target_compile_options(crash_log_test PRIVATE
        $<$<COMPILE_LANGUAGE:CXX>:${SPLAT_CXX_FLAGS}>)
    set_property(TARGET crash_log_test PROPERTY CXX_STANDARD 17)
    # ELF: dladdr names only exported symbols.
    set_property(TARGET crash_log_test PROPERTY ENABLE_EXPORTS ON)
    add_test(NAME crash_log_test COMMAND crash_log_test)
    set_tests_properties(crash_log_test PROPERTIES LABELS "cpu;headless" TIMEOUT 30)
endif()

add_test(NAME subprocess_lifecycle_test COMMAND subprocess_lifecycle_test)
set_tests_properties(subprocess_lifecycle_test PROPERTIES
    LABELS "cpu;headless" TIMEOUT 600)

if(WIN32)
    add_executable(trusted_tool_lookup_test
        ${SS_SRC}/app/gui/tests/trusted_tool_lookup_test.cpp
        ${SS_SRC}/app/utf8.manifest
        ${SS_SRC}/app/gui/Subprocess.cpp)
    target_include_directories(trusted_tool_lookup_test PRIVATE ${SS_SRC})
    target_link_libraries(trusted_tool_lookup_test PRIVATE Threads::Threads)
    set_property(TARGET trusted_tool_lookup_test PROPERTY CXX_STANDARD 17)
    target_compile_options(trusted_tool_lookup_test PRIVATE
        $<$<COMPILE_LANGUAGE:CXX>:${SPLAT_CXX_FLAGS}>)
    add_test(NAME trusted_tool_lookup_test COMMAND trusted_tool_lookup_test)
    set_tests_properties(trusted_tool_lookup_test PROPERTIES
        LABELS "cpu;headless" TIMEOUT 15)
    if(SS_BUILD_SAM)
        add_test(NAME trusted_tool_launch_test COMMAND trusted_tool_lookup_test $<TARGET_FILE:spirula>)
        set_tests_properties(trusted_tool_launch_test PROPERTIES
            LABELS "cpu;headless" TIMEOUT 45)
    endif()
endif()

if(SS_BUILD_SAM)
    add_executable(sam_extract_files_test ${SS_SRC}/app/tests/sam_extract_files_test.cpp
        ${SS_SRC}/app/gui/Subprocess.cpp)
    add_dependencies(sam_extract_files_test spirula)
    target_include_directories(sam_extract_files_test PRIVATE ${SS_SRC})
    target_link_libraries(sam_extract_files_test PRIVATE Threads::Threads ss_vulkan)
    set_property(TARGET sam_extract_files_test PROPERTY CXX_STANDARD 17)
    target_compile_options(sam_extract_files_test PRIVATE
        $<$<COMPILE_LANGUAGE:CXX>:${SPLAT_CXX_FLAGS}>)
    add_test(NAME sam_extract_files_test COMMAND sam_extract_files_test $<TARGET_FILE:spirula>)
    set_tests_properties(sam_extract_files_test PROPERTIES
        LABELS "vulkan;headless" SKIP_RETURN_CODE 77 TIMEOUT 120)
endif()

add_executable(early_stopping_test ${SS_SRC}/app/tests/early_stopping_test.cpp)
target_include_directories(early_stopping_test PRIVATE ${SS_SRC})
set_property(TARGET early_stopping_test PROPERTY CXX_STANDARD 17)
target_compile_options(early_stopping_test PRIVATE
    $<$<COMPILE_LANGUAGE:CXX>:${SPLAT_CXX_FLAGS}>)
add_test(NAME early_stopping_test COMMAND early_stopping_test)
set_tests_properties(early_stopping_test PROPERTIES
    LABELS "cpu;headless" TIMEOUT 15)

add_executable(batch_size_test ${SS_SRC}/app/tests/batch_size_test.cpp)
target_include_directories(batch_size_test PRIVATE ${SS_SRC})
set_property(TARGET batch_size_test PROPERTY CXX_STANDARD 17)
target_compile_options(batch_size_test PRIVATE
    $<$<COMPILE_LANGUAGE:CXX>:${SPLAT_CXX_FLAGS}>)
add_test(NAME batch_size_test COMMAND batch_size_test)
set_tests_properties(batch_size_test PROPERTIES
    LABELS "cpu;headless" TIMEOUT 15)

if(SS_BUILD_SFM)
    add_executable(sfm_feature_files_test ${SS_SRC}/app/tests/sfm_feature_files_test.cpp)
    target_include_directories(sfm_feature_files_test PRIVATE ${SS_SRC})
    target_compile_definitions(sfm_feature_files_test PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN)
    target_link_libraries(sfm_feature_files_test PRIVATE ss_inference_worker)
    set_property(TARGET sfm_feature_files_test PROPERTY CXX_STANDARD 17)
    add_dependencies(sfm_feature_files_test spirula)
    add_test(NAME sfm_feature_files_test COMMAND sfm_feature_files_test $<TARGET_FILE:spirula>)
    set_tests_properties(sfm_feature_files_test PROPERTIES LABELS "cpu;headless" TIMEOUT 60)
endif()

if(NOT WIN32)
    add_executable(http_server_test
        ${SS_SRC}/app/tests/http_server_test.cpp
        ${SS_SRC}/app/webviewer/HttpServer.cpp)
    target_include_directories(http_server_test PRIVATE ${SS_SRC})
    target_link_libraries(http_server_test PRIVATE Threads::Threads)
    set_property(TARGET http_server_test PROPERTY CXX_STANDARD 17)
    add_test(NAME http_server_test COMMAND http_server_test)
    set_tests_properties(http_server_test PROPERTIES LABELS "cpu;headless" TIMEOUT 60)
endif()

add_executable(inference_worker_test ${SS_SRC}/app/tests/inference_worker_test.cpp)
target_include_directories(inference_worker_test PRIVATE ${SS_SRC})
target_link_libraries(inference_worker_test PRIVATE ss_inference_worker)
set_property(TARGET inference_worker_test PROPERTY CXX_STANDARD 17)
add_test(NAME inference_worker_test COMMAND inference_worker_test)
set_tests_properties(inference_worker_test PROPERTIES LABELS "cpu;headless" TIMEOUT 60)

add_executable(inference_worker_devices_test ${SS_SRC}/app/tests/inference_worker_devices_test.cpp)
target_include_directories(inference_worker_devices_test PRIVATE ${SS_SRC})
set_property(TARGET inference_worker_devices_test PROPERTY CXX_STANDARD 17)
add_test(NAME inference_worker_devices_test COMMAND inference_worker_devices_test)
set_tests_properties(inference_worker_devices_test PROPERTIES LABELS "cpu;headless" TIMEOUT 60)
if(SS_BUILD_SAM)
    add_test(NAME geometry_model_budget_test COMMAND geometry_model_budget_test)
    set_tests_properties(geometry_model_budget_test PROPERTIES LABELS "cpu;headless" TIMEOUT 60)
endif()

add_executable(packed_lens_test
    ${SS_SRC}/app/tests/packed_lens_test.cpp
    ${SS_SRC}/app/Pano360.cpp)
ss_configure_app(packed_lens_test)

# A GoPro .360's packing: shapes, tags, and the frames that settle a MAX 2.
add_executable(pano360_test ${SS_SRC}/app/tests/pano360_test.cpp ${SS_SRC}/app/Pano360.cpp
               ${SS_SRC}/app/SphereLenses.cpp)
ss_configure_app(pano360_test)
add_test(NAME pano360_test COMMAND pano360_test)
set_tests_properties(pano360_test PROPERTIES LABELS "cpu;headless" TIMEOUT 60)

add_executable(security_media_pano360 ${SS_SRC}/app/tests/security_media_pano360.cpp
               ${SS_SRC}/app/Pano360.cpp ${SS_SRC}/app/SphereLenses.cpp)
ss_configure_app(security_media_pano360)
add_test(NAME security_media_pano360 COMMAND security_media_pano360)
set_tests_properties(security_media_pano360 PROPERTIES LABELS "cpu;headless" TIMEOUT 15)

add_executable(security_media_svg
    ${SS_SRC}/app/tests/security_media_svg.cpp
    ${SS_SRC}/app/FrameMask.cpp
    ${SS_SRC}/app/SphereLenses.cpp
    ${SS_SRC}/app/FrameMaskSvg.cpp
    ${SS_SRC}/app/FrameLook.cpp)
ss_configure_app(security_media_svg)
add_test(NAME security_media_svg COMMAND security_media_svg)
set_tests_properties(security_media_svg PROPERTIES LABELS "cpu;headless" TIMEOUT 15)

if(TARGET security_media_telemetry)
    add_test(NAME security_media_telemetry COMMAND security_media_telemetry)
    set_tests_properties(security_media_telemetry PROPERTIES LABELS "cpu;headless" TIMEOUT 15)
endif()

# A scan written out as a dataset, then read back by the trainer's parser.
add_executable(e57_dataset_test
    ${SS_SRC}/app/tests/e57_dataset_test.cpp
    ${SS_SRC}/app/E57Dataset.cpp
    ${SS_SRC}/app/ScanDepth.cpp
    ${SS_SRC}/app/DepthPng.cpp)
ss_configure_app(e57_dataset_test)

add_executable(scan_depth_test
    ${SS_SRC}/app/tests/scan_depth_test.cpp
    ${SS_SRC}/app/ScanDepth.cpp)
ss_configure_app(scan_depth_test)

add_executable(lidar_align_test
    ${SS_SRC}/app/tests/lidar_align_test.cpp
    ${SS_SRC}/app/LidarAlign.cpp
    ${SS_SRC}/app/AlignLive.cpp
    ${SS_SRC}/app/AlignRecorder.cpp
    ${SS_SRC}/app/E57Dataset.cpp
    ${SS_SRC}/app/ScanDepth.cpp
    ${SS_SRC}/app/DepthPng.cpp)
ss_configure_app(lidar_align_test)

add_executable(system_recorder_test
    ${SS_SRC}/app/tests/system_recorder_test.cpp)
ss_configure_app(system_recorder_test)

# The stencil shapes, spelling and fill, with no GUI: FrameMask.cpp is compiled
# into the CLI too, so this must link without imgui.
add_executable(frame_mask_test
    ${SS_SRC}/app/tests/frame_mask_test.cpp
    ${SS_SRC}/app/FrameMask.cpp
    ${SS_SRC}/app/SphereLenses.cpp
    ${SS_SRC}/app/FrameMaskSvg.cpp
    ${SS_SRC}/app/FrameLook.cpp)
ss_configure_app(frame_mask_test)

add_executable(ffmpeg_probe_test
    ${SS_SRC}/app/tests/ffmpeg_probe_test.cpp
    ${SS_SRC}/app/FfmpegVideo.cpp)
ss_configure_app(ffmpeg_probe_test)

# The GUI files with no GUI in them: the plan that decides which steps of a
# dataset run are kept or redone, and the preset serializers. Named rather
# than globbed -- each such test names its own sources.
if(SS_BUILD_GUI)
    add_executable(gui_frame_pacing_test ${SS_SRC}/app/gui/tests/gui_frame_pacing_test.cpp)
    target_include_directories(gui_frame_pacing_test PRIVATE ${SS_SRC})
    target_compile_features(gui_frame_pacing_test PRIVATE cxx_std_17)
    target_compile_options(gui_frame_pacing_test PRIVATE ${SPLAT_CXX_FLAGS})
    add_test(NAME gui_frame_pacing_test COMMAND gui_frame_pacing_test)
    set_tests_properties(gui_frame_pacing_test PROPERTIES LABELS "cpu;headless" TIMEOUT 10)

    add_executable(command_argv_test
        ${SS_SRC}/app/gui/tests/command_argv_test.cpp)
    ss_configure_app(command_argv_test)

    add_executable(hardware_splat_test
        ${SS_SRC}/app/gui/tests/hardware_splat_test.cpp
        ${SS_SRC}/app/gui/HardwareSplatRenderer.cpp
        ${SS_SRC}/app/gui/HardwareSplatGpuSort.cpp
        ${SS_SRC}/app/gui/GlLoader.cpp)
    ss_configure_app(hardware_splat_test)
    target_link_libraries(hardware_splat_test PRIVATE glfw OpenGL::GL)

    add_executable(dense_live_preview_test
        ${SS_SRC}/app/gui/tests/dense_live_preview_test.cpp
        ${SS_SRC}/app/gui/SfmProgress.cpp
        ${SS_SRC}/app/gui/PreviewRenderer.cpp
        ${SS_SRC}/app/gui/GlLoader.cpp)
    ss_configure_app(dense_live_preview_test)
    target_link_libraries(dense_live_preview_test PRIVATE glfw OpenGL::GL)

    if(SS_BUILD_SFM)
        add_executable(sfm_live_preview_test
            ${SS_SRC}/app/gui/tests/sfm_live_preview_test.cpp
            ${SS_SRC}/app/gui/SfmProgress.cpp)
        ss_configure_app(sfm_live_preview_test)
        target_link_libraries(sfm_live_preview_test PRIVATE ss_sfm)

        # The option table as the dataset panel reads it, against the real one.
        add_executable(sfm_options_test
            ${SS_SRC}/app/gui/tests/sfm_options_test.cpp
            ${SS_SRC}/app/gui/SfmOptions.cpp)
        ss_configure_app(sfm_options_test)
        target_link_libraries(sfm_options_test PRIVATE ss_sfm)
        target_compile_definitions(sfm_options_test PRIVATE SS_TOOL_SFM=1)
        add_test(NAME sfm_options_test COMMAND sfm_options_test $<TARGET_FILE:spirula>)
        set_tests_properties(sfm_options_test PROPERTIES LABELS "cpu;headless" TIMEOUT 30)
    endif()

    add_executable(align_fit_test
        ${SS_SRC}/app/gui/tests/align_fit_test.cpp)
    ss_configure_app(align_fit_test)

    add_executable(progress_clock_test
        ${SS_SRC}/app/gui/tests/progress_clock_test.cpp
        ${SS_SRC}/app/gui/ProgressClock.cpp)
    ss_configure_app(progress_clock_test)

    add_executable(desktop_entry_test
        ${SS_SRC}/app/gui/tests/desktop_entry_test.cpp)
    ss_configure_app(desktop_entry_test)

    add_executable(recent_list_test
        ${SS_SRC}/app/gui/tests/recent_list_test.cpp
        ${SS_SRC}/app/gui/RecentList.cpp)
    ss_configure_app(recent_list_test)

    add_executable(attributes_test
        ${SS_SRC}/app/gui/tests/attributes_test.cpp
        ${SS_SRC}/app/gui/edit/Attributes.cpp
        ${SS_SRC}/app/gui/edit/EditDoc.cpp
        ${SS_SRC}/app/gui/edit/ElementGrid.cpp
        ${SS_SRC}/app/gui/edit/Selection.cpp)
    ss_configure_app(attributes_test)

    add_executable(distance_scale_test
        ${SS_SRC}/app/gui/tests/distance_scale_test.cpp
        ${SS_SRC}/app/gui/edit/DistanceScaleTool.cpp
        ${SS_SRC}/app/gui/edit/SelectShape.cpp
        ${SS_SRC}/app/gui/edit/EditDoc.cpp
        ${SS_SRC}/app/gui/edit/ElementGrid.cpp
        ${SS_SRC}/app/gui/edit/Selection.cpp
        ${SS_SRC}/app/gui/Layout.cpp
        ${SS_SRC}/app/gui/Icons.cpp
        ${SS_SRC}/app/gui/Automation.cpp
        ${SS_SRC}/app/AppPaths.cpp)
    ss_configure_app(distance_scale_test)
    target_link_libraries(distance_scale_test PRIVATE imgui_glfw OpenGL::GL)

    add_executable(rig_guess_test
        ${SS_SRC}/app/gui/tests/rig_guess_test.cpp
        ${SS_SRC}/app/gui/RigGuess.cpp)
    ss_configure_app(rig_guess_test)

    add_executable(render_project_test
        ${SS_SRC}/app/gui/tests/render_project_test.cpp
        ${SS_SRC}/app/gui/render/FlightFit.cpp
        ${SS_SRC}/app/gui/render/GifWriter.cpp
        ${SS_SRC}/app/gui/render/LensPresets.cpp
        ${SS_SRC}/app/gui/render/Panorama.cpp
        ${SS_SRC}/app/gui/render/RenderProject.cpp
        ${SS_SRC}/app/gui/render/ThinLens.cpp
        ${SS_SRC}/app/gui/render/Trajectory.cpp)
    ss_configure_app(render_project_test)
    add_test(NAME render_project_test COMMAND render_project_test)
    set_tests_properties(render_project_test PROPERTIES LABELS "cpu;headless" TIMEOUT 60)

    add_executable(mesh_save_test
        ${SS_SRC}/app/gui/tests/mesh_save_test.cpp
        ${SS_SRC}/app/gui/edit/EditDoc.cpp
        ${SS_SRC}/app/gui/edit/MeshDoc.cpp
        ${SS_SRC}/app/gui/edit/SelectShape.cpp
        ${SS_SRC}/app/gui/edit/Selection.cpp)
    ss_configure_app(mesh_save_test)
    add_test(NAME mesh_save_test COMMAND mesh_save_test)
    set_tests_properties(mesh_save_test PROPERTIES LABELS "cpu;headless" TIMEOUT 60)

    add_executable(preset_roundtrip_test
        ${SS_SRC}/app/gui/tests/preset_roundtrip_test.cpp
        ${SS_SRC}/app/gui/DatasetPreset.cpp
        ${SS_SRC}/app/gui/SfmOptions.cpp
        ${SS_SRC}/app/gui/MeshJob.cpp
        ${SS_SRC}/app/gui/MeshPreset.cpp
        ${SS_SRC}/app/gui/PresetFile.cpp
        ${SS_SRC}/app/AppPaths.cpp)
    ss_configure_app(preset_roundtrip_test)

    add_executable(match_matrix_editor_test
        ${SS_SRC}/app/gui/tests/match_matrix_editor_test.cpp
        ${SS_SRC}/app/gui/MatchMatrixEditor.cpp
        ${SS_SRC}/app/gui/MatchMatrix.cpp
        ${SS_SRC}/app/gui/PairPreview.cpp
        ${SS_SRC}/app/gui/Picture.cpp
        ${SS_SRC}/app/gui/SfmProgress.cpp
        ${SS_SRC}/app/gui/GlLoader.cpp
        ${SS_SRC}/app/gui/Layout.cpp
        ${SS_SRC}/app/gui/Icons.cpp
        ${SS_SRC}/app/gui/Automation.cpp
        ${SS_SRC}/app/AppPaths.cpp
        ${SS_SRC}/app/FrameMask.cpp
        ${SS_SRC}/app/SphereLenses.cpp
        ${SS_SRC}/app/FrameMaskSvg.cpp
        ${SS_SRC}/app/FrameLook.cpp
        ${SS_SRC}/app/FfmpegVideo.cpp
        ${SS_SRC}/app/gui/HeifPhoto.cpp)
    ss_configure_app(match_matrix_editor_test)
    target_link_libraries(match_matrix_editor_test PRIVATE imgui_glfw OpenGL::GL)
    target_compile_definitions(match_matrix_editor_test PRIVATE SS_TOOL_SFM=1)

    add_executable(stencil_edit_test
        ${SS_SRC}/app/gui/tests/stencil_edit_test.cpp
        ${SS_SRC}/app/gui/StencilEdit.cpp
        ${SS_SRC}/app/gui/StencilPreset.cpp
        ${SS_SRC}/app/gui/PresetFile.cpp
        ${SS_SRC}/app/AppPaths.cpp
        ${SS_SRC}/app/FrameMask.cpp
        ${SS_SRC}/app/SphereLenses.cpp
        ${SS_SRC}/app/FrameMaskSvg.cpp
        ${SS_SRC}/app/FrameLook.cpp)
    ss_configure_app(stencil_edit_test)

    add_executable(stencil_rows_test
        ${SS_SRC}/app/gui/tests/stencil_rows_test.cpp
        ${SS_SRC}/app/gui/StencilRows.cpp
        ${SS_SRC}/app/FrameMask.cpp
        ${SS_SRC}/app/SphereLenses.cpp
        ${SS_SRC}/app/FrameMaskSvg.cpp
        ${SS_SRC}/app/FrameLook.cpp)
    ss_configure_app(stencil_rows_test)

    # The mask editor's layer, document and session, none of which draw.
    add_executable(mask_doc_test
        ${SS_SRC}/app/gui/tests/mask_doc_test.cpp
        ${SS_SRC}/app/gui/mask/MaskLayer.cpp
        ${SS_SRC}/app/gui/mask/MaskDoc.cpp
        ${SS_SRC}/app/gui/mask/MaskAdd.cpp
        ${SS_SRC}/app/gui/mask/MaskSam.cpp
        ${SS_SRC}/app/gui/mask/MaskSession.cpp
        ${SS_SRC}/app/gui/mask/MaskWindow.cpp
        ${SS_SRC}/app/gui/edit/EditDoc.cpp
        ${SS_SRC}/app/gui/edit/SelectShape.cpp
        ${SS_SRC}/app/gui/edit/Selection.cpp
        ${SS_SRC}/app/FrameMask.cpp
        ${SS_SRC}/app/SphereLenses.cpp
        ${SS_SRC}/app/FrameMaskSvg.cpp
        ${SS_SRC}/app/FrameLook.cpp
        ${SS_SRC}/app/gui/mask/Livewire.cpp
        ${SS_SRC}/app/gui/mask/PathTool.cpp
        ${SS_SRC}/app/gui/mask/PenTool.cpp
        ${SS_SRC}/app/gui/Picture.cpp
        ${SS_SRC}/app/gui/mask/MaskSlideshow.cpp)
    ss_configure_app(mask_doc_test)

    # The frames reel DatasetPrep fills, without FilmReelView.cpp's drawing.
    set(SS_FILM_REEL_SOURCES
        ${SS_SRC}/app/gui/FilmReel.cpp
        ${SS_SRC}/app/gui/Picture.cpp
        ${SS_SRC}/app/gui/SfmProgress.cpp)

    # DatasetPrep's two seams with the mask editor's layer folder, run for
    # real. Built without SS_BUILD_SAM or the video decoder: no model.
    add_executable(dataset_prep_test
        ${SS_SRC}/app/gui/tests/dataset_prep_test.cpp
        ${SS_SRC}/app/gui/DatasetPrep.cpp
        ${SS_SRC}/app/gui/HeifPhoto.cpp
        ${SS_SRC}/app/gui/FrameSelect.cpp
        ${SS_SRC}/app/gui/PickSheet.cpp
        ${SS_SRC}/app/FrameSharpness.cpp
        ${SS_SRC}/app/FfmpegVideo.cpp
        ${SS_SRC}/app/Pano360Probe.cpp
        ${SS_SRC}/app/gui/PrepProgress.cpp
        ${SS_SRC}/app/gui/ProgressClock.cpp
        ${SS_SRC}/app/gui/DatasetRecord.cpp
        ${SS_SRC}/app/gui/mask/MaskLayer.cpp
        ${SS_SRC}/app/FrameMask.cpp
        ${SS_SRC}/app/SphereLenses.cpp
        ${SS_SRC}/app/FrameMaskSvg.cpp
        ${SS_SRC}/app/FrameLook.cpp
        ${SS_SRC}/app/FrameMotion.cpp
        ${SS_SRC}/app/CubeLut.cpp
        ${SS_SRC}/app/LogLuts.cpp
        ${SS_SRC}/app/Pano360.cpp
        ${SS_FILM_REEL_SOURCES})
    ss_configure_app(dataset_prep_test)

    # SS_TOOL_SFM on the loader's own files alone: DatasetPrep.cpp would want
    # the telemetry readers with it, and ss_sfm brings the video decoder.
    add_library(stored_views_core OBJECT
        ${SS_SRC}/app/gui/StoredViews.cpp
        ${SS_SRC}/app/gui/SfmProgress.cpp
        ${SS_SRC}/app/AlignLive.cpp
        ${SS_SRC}/app/TrackFile.cpp
        ${SS_SRC}/sfm/core/Progress.cpp
        ${SS_SRC}/sfm/slam/Trajectory.cpp)
    ss_configure_app(stored_views_core)
    target_compile_definitions(stored_views_core PRIVATE SS_TOOL_SFM=1)
    get_target_property(SS_STORED_VIEWS_TEST_SOURCES dataset_prep_test SOURCES)
    list(REMOVE_ITEM SS_STORED_VIEWS_TEST_SOURCES
        ${SS_SRC}/app/gui/tests/dataset_prep_test.cpp
        ${SS_SRC}/app/gui/SfmProgress.cpp)
    add_executable(stored_views_test
        ${SS_SRC}/app/gui/tests/stored_views_test.cpp
        ${SS_STORED_VIEWS_TEST_SOURCES}
        $<TARGET_OBJECTS:stored_views_core>)
    ss_configure_app(stored_views_test)
    add_test(NAME stored_views_test COMMAND stored_views_test)
    set_tests_properties(stored_views_test PROPERTIES LABELS "cpu;headless" TIMEOUT 60)

    if(SS_BUILD_SAM)
        get_target_property(SS_DATASET_PREP_TEST_SOURCES dataset_prep_test SOURCES)
        list(REMOVE_ITEM SS_DATASET_PREP_TEST_SOURCES
            ${SS_SRC}/app/gui/tests/dataset_prep_test.cpp)
        add_executable(dataset_prep_streaming_test
            ${SS_SRC}/app/gui/tests/dataset_prep_streaming_test.cpp
            ${SS_DATASET_PREP_TEST_SOURCES}
            ${SS_SRC}/app/AppPaths.cpp
            ${SS_SRC}/app/FrameExtract.cpp
            ${SS_SRC}/app/BagDecode.cpp
            ${SS_SRC}/app/FrameDecodeFfmpeg.cpp
            ${SS_SRC}/app/gui/BagFrames.cpp
            ${SS_SRC}/app/gui/PreviewFrames.cpp)
        ss_configure_app(dataset_prep_streaming_test)
        target_compile_definitions(dataset_prep_streaming_test PRIVATE
            SS_BUILD_SAM=1 SS_HAVE_BLUR_GPU=1)
        target_link_libraries(dataset_prep_streaming_test PRIVATE ss_mask_worker ss_sam ss_blur)
        add_test(NAME dataset_mask_resume_complete_test COMMAND dataset_prep_streaming_test --complete-only)
        set_tests_properties(dataset_mask_resume_complete_test PROPERTIES LABELS "cpu;headless" TIMEOUT 30)
        add_test(NAME dataset_rosbag_extract_test COMMAND dataset_prep_streaming_test --rosbag-only)
        set_tests_properties(dataset_rosbag_extract_test PROPERTIES
            LABELS "vulkan;headless" TIMEOUT 60 SKIP_RETURN_CODE 77)
        if(SS_ENABLE_PATENTED)
            target_sources(dataset_prep_streaming_test PRIVATE
                ${SS_SRC}/app/FrameDecodeVulkan.cpp)
            target_link_libraries(dataset_prep_streaming_test PRIVATE ss_video)
        endif()
    endif()

    # Which steps a dataset run reuses and which it redoes, against records
    # written to a scratch workspace. The same sources as above, no model.
    add_executable(dataset_plan_test
        ${SS_SRC}/app/gui/tests/dataset_plan_test.cpp
        ${SS_SRC}/app/gui/DatasetPlan.cpp
        ${SS_SRC}/app/gui/LensTable.cpp
        ${SS_SRC}/app/gui/SfmOptions.cpp
        ${SS_SRC}/app/gui/DatasetRecord.cpp
        ${SS_SRC}/app/gui/DatasetPrep.cpp
        ${SS_SRC}/app/gui/HeifPhoto.cpp
        ${SS_SRC}/app/gui/FrameSelect.cpp
        ${SS_SRC}/app/gui/PickSheet.cpp
        ${SS_SRC}/app/FrameSharpness.cpp
        ${SS_SRC}/app/FfmpegVideo.cpp
        ${SS_SRC}/app/Pano360Probe.cpp
        ${SS_SRC}/app/gui/PrepProgress.cpp
        ${SS_SRC}/app/gui/ProgressClock.cpp
        ${SS_SRC}/app/gui/mask/MaskLayer.cpp
        ${SS_SRC}/app/FrameMask.cpp
        ${SS_SRC}/app/SphereLenses.cpp
        ${SS_SRC}/app/FrameMaskSvg.cpp
        ${SS_SRC}/app/FrameLook.cpp
        ${SS_SRC}/app/FrameMotion.cpp
        ${SS_SRC}/app/CubeLut.cpp
        ${SS_SRC}/app/LogLuts.cpp
        ${SS_SRC}/app/Pano360.cpp
        ${SS_FILM_REEL_SOURCES})
    ss_configure_app(dataset_plan_test)
    add_test(NAME dataset_plan_test COMMAND dataset_plan_test)
    set_tests_properties(dataset_plan_test PROPERTIES LABELS "cpu;headless" TIMEOUT 60)

    get_target_property(SS_BATCH_TEST_SOURCES dataset_plan_test SOURCES)
    list(REMOVE_ITEM SS_BATCH_TEST_SOURCES
        ${SS_SRC}/app/gui/tests/dataset_plan_test.cpp)
    add_executable(batch_process_test
        ${SS_SRC}/app/gui/tests/batch_process_test.cpp
        ${SS_BATCH_TEST_SOURCES}
        ${SS_SRC}/app/gui/BatchProcess.cpp
        ${SS_SRC}/app/gui/SourceList.cpp
        ${SS_SRC}/app/gui/RigGuess.cpp
        ${SS_SRC}/app/gui/DatasetPreset.cpp
        ${SS_SRC}/app/gui/TrainPreset.cpp
        ${SS_SRC}/app/gui/MeshPreset.cpp
        ${SS_SRC}/app/gui/MeshJob.cpp
        ${SS_SRC}/app/gui/StencilPreset.cpp
        ${SS_SRC}/app/gui/StencilRows.cpp
        ${SS_SRC}/app/gui/PresetFile.cpp
        ${SS_SRC}/app/AppPaths.cpp)
    ss_configure_app(batch_process_test)
endif()

# `--licenses` through the real binary (Main.cpp), not a stand-in for it.
if(SS_BUILD_SAM)
    add_executable(licenses_cli_test ${SS_SRC}/app/tests/licenses_cli_test.cpp)
    add_dependencies(licenses_cli_test spirula)
    target_compile_definitions(licenses_cli_test PRIVATE
        SS_SPIRULA_EXE="$<TARGET_FILE:spirula>" SS_EXPECT_FLEXGLUE=$<BOOL:${SS_BUILD_SFM}>
        SS_EXPECT_GUI=$<BOOL:${SS_BUILD_GUI}>)
    set_property(TARGET licenses_cli_test PROPERTY CXX_STANDARD 17)
    target_compile_options(licenses_cli_test PRIVATE
        $<$<COMPILE_LANGUAGE:CXX>:${SPLAT_CXX_FLAGS}>)
endif()

# Unknown commands and options through the real binary, in every build.
add_executable(cli_arguments_test ${SS_SRC}/app/tests/cli_arguments_test.cpp)
add_dependencies(cli_arguments_test spirula)
target_compile_definitions(cli_arguments_test PRIVATE
    SS_SPIRULA_EXE="$<TARGET_FILE:spirula>"
    SS_EXPECT_GUI=$<BOOL:${SS_BUILD_GUI}>)
set_property(TARGET cli_arguments_test PROPERTY CXX_STANDARD 17)
target_compile_options(cli_arguments_test PRIVATE $<$<COMPILE_LANGUAGE:CXX>:${SPLAT_CXX_FLAGS}>)
add_test(NAME cli_arguments_test COMMAND cli_arguments_test)

# ---------------------------------------------------------------------------
# One copy of each source per executable: a file also archived in a static
# library it links is defined twice once the linker pulls that member, which
# some toolchains do and others do not (#224).
# ---------------------------------------------------------------------------
function(ss_compiled_sources target out)
    get_target_property(srcs ${target} SOURCES)
    get_target_property(dir ${target} SOURCE_DIR)
    set(abs "")
    foreach(s IN LISTS srcs)
        if(s MATCHES "\\.(c|cc|cpp|cxx|cu|mm)$" AND NOT s MATCHES "\\$<")
            get_filename_component(s "${s}" ABSOLUTE BASE_DIR "${dir}")
            list(APPEND abs "${s}")
        endif()
    endforeach()
    set(${out} "${abs}" PARENT_SCOPE)
endfunction()

get_property(ss_dup_targets DIRECTORY PROPERTY BUILDSYSTEM_TARGETS)
foreach(exe IN LISTS ss_dup_targets)
    get_target_property(type ${exe} TYPE)
    if(NOT type STREQUAL "EXECUTABLE")
        continue()
    endif()
    ss_compiled_sources(${exe} own)
    get_target_property(queue ${exe} LINK_LIBRARIES)
    set(seen "")
    while(NOT queue STREQUAL "")
        list(POP_FRONT queue lib)
        if(NOT TARGET "${lib}" OR lib IN_LIST seen)
            continue()
        endif()
        list(APPEND seen ${lib})
        get_target_property(lib_type ${lib} TYPE)
        get_target_property(imported ${lib} IMPORTED)
        if(imported OR NOT lib_type STREQUAL "STATIC_LIBRARY")
            continue()
        endif()
        if(NOT DEFINED ss_archived_${lib})
            ss_compiled_sources(${lib} ss_archived_${lib})
        endif()
        foreach(s IN LISTS own)
            if(s IN_LIST ss_archived_${lib})
                message(SEND_ERROR "${exe} compiles ${s}, which ${lib} archives too")
            endif()
        endforeach()
        get_target_property(deps ${lib} LINK_LIBRARIES)
        list(APPEND queue ${deps})
    endwhile()
endforeach()
