# SS_BUILD_SAM: the GPU inference layer (src/nn/) and what currently sits
# on it -- SAM 2 / SAM 3 segmentation (src/sam/) and, when patented modules are
# enabled, hardware video decoding (src/video/).
#
# Defines:
#   ss_nn      the reusable inference layer (Vulkan runtime + tensor + ops)
#   ss_sam     SAM 2 / SAM 3 on top of it
#   ss_video   demux + VK_KHR_video_decode_*  (SS_ENABLE_PATENTED only)
#   nn_ops_test / sam_pipeline_test   one executable per src/*/tests/*.cpp
#
# The `spirula-sam` CLI lives with the other app targets, in SsApps.cmake.
#
# Like cmake/SsSfm.cmake, this needs Vulkan and slangc but NOT the compute
# backend: src/nn/vk/ is its own Vulkan context, so the module builds
# identically under either SS_BACKEND.
#
# Shaders: one slangc edge per .slang module (all of a file's entry points land
# in one blob, which is what the pipeline cache's "<stem>.<entry>" key expects),
# then one generated TU per library that registers its blobs with
# nn/vk/EmbeddedSpirv.h's process registry. Three libraries, one pipeline cache.

include(SsVulkan)
ss_vulkan_lib()
find_package(Threads REQUIRED)

include(SsSlang)
ss_find_slangc(SS_NN_SLANGC)

set(SS_NN_SHADER_ROOT ${SS_SRC}/nn/shaders)

# Serialize slangc.
#
# Several slangc processes at once crash it intermittently (0xC0000005 /
# 0xC0000409 on Windows, on a varying subset of the modules; a plain rerun
# succeeds). Whatever the shared state is, this shader set compiles in a few
# seconds, so a one-wide pool costs nothing and turns a flaky build into a
# reliable one. The SfM and engine shader sets have not hit it; revisit if a
# future slangc proves safe.
set_property(GLOBAL APPEND PROPERTY JOB_POOLS ss_nn_slangc=1)

# ---------------------------------------------------------------------------
# ss_nn_shaders(<tag> <shader_dir> <out_embed_target> [<included file>...])
#
# Compiles every .slang in <shader_dir> (files starting with '_' are
# include-only helpers) and returns the generated registry's archive.
# ---------------------------------------------------------------------------
function(ss_nn_shaders tag shader_dir out_embed_target)
    set(_spv_dir ${CMAKE_CURRENT_BINARY_DIR}/nn_spirv/${tag})
    file(MAKE_DIRECTORY ${_spv_dir})

    file(GLOB _shaders CONFIGURE_DEPENDS ${shader_dir}/*.slang)
    if(NOT _shaders)
        message(FATAL_ERROR "no .slang files under ${shader_dir}")
    endif()
    # Helpers live in .slang files too and any module may include any of them,
    # so every blob depends on the whole shared set: a helper edit rebuilds all
    # of them. The set is small enough that parsing includes would not pay.
    file(GLOB _common CONFIGURE_DEPENDS ${SS_NN_SHADER_ROOT}/*.slang)

    set(_args -target spirv -O3 -fvk-use-entrypoint-name
              -matrix-layout-row-major -I${SS_NN_SHADER_ROOT})
    if(SS_DEBUG_SYMBOLS)
        list(APPEND _args -g2)
    endif()

    set(_fp16_modules gemm gemm_coop gemm_coop_fast attention attention_coop
                      attention_coop2 norm elementwise misc misc_wide)
    set(_blobs "")
    foreach(_src ${_shaders})
        get_filename_component(_stem ${_src} NAME_WE)
        if(_stem MATCHES "^_")
            continue()
        endif()
        set(_out ${_spv_dir}/${_stem}.spv)
        add_custom_command(OUTPUT ${_out}
            COMMAND ${SS_NN_SLANGC} ${_src} -o ${_out} ${_args}
            DEPENDS ${_shaders} ${_common} ${ARGN}
            COMMENT "SPIR-V ${_stem}"
            JOB_POOL ss_nn_slangc
            VERBATIM)
        list(APPEND _blobs ${_out})
        if(tag STREQUAL "nn" AND _stem IN_LIST _fp16_modules)
            set(_fp16 ${_spv_dir}/${_stem}_f16.spv)
            add_custom_command(OUTPUT ${_fp16}
                COMMAND ${SS_NN_SLANGC} ${_src} -o ${_fp16} ${_args} -DNN_FP16_ACTIVATIONS
                DEPENDS ${_shaders} ${_common}
                COMMENT "SPIR-V ${_stem}_f16"
                JOB_POOL ss_nn_slangc
                VERBATIM)
            list(APPEND _blobs ${_fp16})
        endif()
    endforeach()

    list(LENGTH _blobs _n)
    message(STATUS "Inference SPIR-V (${tag}): ${_n} modules")

    set(_embed ${CMAKE_CURRENT_BINARY_DIR}/nn_shaders_${tag}.cpp)
    ss_embed_spirv(_embed_target ${_embed} ${_spv_dir}/blobs.txt
        "Embedding SPIR-V (${tag}: ${_n} modules)"
        BLOBS ${_blobs} FLAGS --nn ${tag})
    target_include_directories(${_embed_target} PRIVATE ${SS_SRC})

    set(${out_embed_target} ${_embed_target} PARENT_SCOPE)
endfunction()

# ---------------------------------------------------------------------------
# ss_nn -- the reusable inference layer
# ---------------------------------------------------------------------------
ss_nn_shaders(nn ${SS_SRC}/nn/shaders SS_NN_EMBED)

file(GLOB_RECURSE SS_NN_SOURCES CONFIGURE_DEPENDS ${SS_SRC}/nn/*.cpp)
list(FILTER SS_NN_SOURCES EXCLUDE REGEX "/tests/")

add_library(ss_nn STATIC
    ${SS_NN_SOURCES}
    # Instantiated once for the repository. As archive members these are only
    # pulled in when nothing else provides them, so a target that also links
    # the engine (spirula-gui) does not see a duplicate definition.
    ${SS_SRC}/external/stb_image_impl.cpp
    ${SS_SRC}/external/stb_image_write_impl.cpp
    ${SS_SRC}/core/ExrImage.cpp
    ${SS_SRC}/core/IccProfile.cpp
    ${SS_SRC}/core/ImageFile.cpp
    ${SS_SRC}/core/MappedFile.cpp
    ${SS_SRC}/core/TiffImage.cpp
    ${SS_SRC}/external/miniz.c
    ${SS_SRC}/external/zstd/zstd.c
)
target_include_directories(ss_nn PUBLIC ${SS_SRC})
# PUBLIC and on ss_nn, not on ss_video: the flag means "this build
# contains the video decoder", and what reads it is nn/vk/Context.cpp, which
# has to request a video-decode queue at device creation -- before any decoder
# exists to ask for one.
if(SS_ENABLE_PATENTED)
    target_compile_definitions(ss_nn PUBLIC SS_HAVE_VIDEO=1)
endif()
target_link_libraries(ss_nn PUBLIC ss_vulkan Threads::Threads PRIVATE ${SS_NN_EMBED})
if(SS_NN_METAL)
    # Compiled as CXX, which clang reads as Objective-C++ from the extension.
    # No enable_language(OBJCXX): it would turn every .m (GLFW's Cocoa layer)
    # into Objective-C++ too; cmake/SsApps.cmake does NativeDialogMac.mm the same way.
    target_sources(ss_nn PRIVATE ${SS_SRC}/nn/OpMetal.mm ${SS_SRC}/nn/vk/MetalInterop.mm)
    set_source_files_properties(${SS_SRC}/nn/OpMetal.mm ${SS_SRC}/nn/vk/MetalInterop.mm
        PROPERTIES COMPILE_OPTIONS "-fobjc-arc")
    target_compile_definitions(ss_nn PRIVATE SS_HAVE_NN_METAL=1)
    target_link_libraries(ss_nn PUBLIC "-framework Metal" "-framework Foundation"
        "-framework MetalPerformanceShaders" "-framework MetalPerformanceShadersGraph")
endif()
target_compile_options(ss_nn PRIVATE
    $<$<COMPILE_LANGUAGE:CXX>:${SPLAT_CXX_FLAGS}>
    $<$<COMPILE_LANGUAGE:C>:${SPLAT_C_FLAGS}>)
set_property(TARGET ss_nn PROPERTY CXX_STANDARD 17)

# ---------------------------------------------------------------------------
# ss_swin -- the Swin backbone BiRefNet and Grounding DINO share; ss_birefnet,
# ss_gdino, ss_ssnet -- subject masks, text boxes, Spirula's own networks.
# Their forward passes are nn/ ops; ssnet's shaders turn its head into bytes.
# ---------------------------------------------------------------------------
ss_nn_shaders(ssnet ${SS_SRC}/ssnet/shaders SS_SSNET_EMBED)
foreach(_lib swin birefnet gdino ssnet)
    file(GLOB_RECURSE _srcs CONFIGURE_DEPENDS ${SS_SRC}/${_lib}/*.cpp)
    list(FILTER _srcs EXCLUDE REGEX "/tests/")
    add_library(ss_${_lib} STATIC ${_srcs})
    target_compile_options(ss_${_lib} PRIVATE
        $<$<COMPILE_LANGUAGE:CXX>:${SPLAT_CXX_FLAGS}>)
    set_property(TARGET ss_${_lib} PROPERTY CXX_STANDARD 17)
endforeach()
target_link_libraries(ss_swin PUBLIC ss_nn)
target_link_libraries(ss_birefnet PUBLIC ss_swin)
target_link_libraries(ss_gdino PUBLIC ss_swin)
target_link_libraries(ss_ssnet PUBLIC ss_nn PRIVATE ${SS_SSNET_EMBED})

# ---------------------------------------------------------------------------
# ss_sam -- SAM 2 / SAM 3
# ---------------------------------------------------------------------------
ss_nn_shaders(sam ${SS_SRC}/sam/shaders SS_SAM_EMBED)

file(GLOB_RECURSE SS_SAM_SOURCES CONFIGURE_DEPENDS ${SS_SRC}/sam/*.cpp)
list(FILTER SS_SAM_SOURCES EXCLUDE REGEX "/tests/")

add_library(ss_sam STATIC ${SS_SAM_SOURCES})
# Masking.cpp is the one mask policy, and Grounding DINO, BiRefNet and the
# Spirula class masks are models it drives.
target_link_libraries(ss_sam PUBLIC ss_nn ss_gdino ss_birefnet ss_ssnet PRIVATE ${SS_SAM_EMBED})
target_compile_options(ss_sam PRIVATE
    $<$<COMPILE_LANGUAGE:CXX>:${SPLAT_CXX_FLAGS}>)
set_property(TARGET ss_sam PROPERTY CXX_STANDARD 17)

# ---------------------------------------------------------------------------
# ss_aliked -- the ALIKED / LightGlue learned SfM frontend
#
# Its checkpoints are ONNX files fetched from COLMAP's releases and parsed in
# process, so this needs no protobuf, no onnxruntime and no converter --
# src/nn/io/Onnx.cpp is a varint walk.
#
# The ops it needs that nn/ did not have -- deformable convolution, point-wise
# grid sample, average pooling, row L2 normalization -- are general and went
# into nn/shaders. What is here is only what could not be general: the
# detector's suppression rule and soft-argmax, and its coordinate conversions.
# ---------------------------------------------------------------------------
ss_nn_shaders(aliked ${SS_SRC}/aliked/shaders SS_ALIKED_EMBED)

file(GLOB_RECURSE SS_ALIKED_SOURCES CONFIGURE_DEPENDS ${SS_SRC}/aliked/*.cpp)
list(FILTER SS_ALIKED_SOURCES EXCLUDE REGEX "/tests/")

add_library(ss_aliked STATIC ${SS_ALIKED_SOURCES})
target_link_libraries(ss_aliked PUBLIC ss_nn PRIVATE ${SS_ALIKED_EMBED})
target_compile_options(ss_aliked PRIVATE
    $<$<COMPILE_LANGUAGE:CXX>:${SPLAT_CXX_FLAGS}>)
set_property(TARGET ss_aliked PROPERTY CXX_STANDARD 17)

# ---------------------------------------------------------------------------
# ss_loma -- the LoMa frontend (DaD + DeDoDe + the LoMa matcher). Same shape as
# ss_aliked; the one general op it needed, bicubic resize, went into nn/.
# ---------------------------------------------------------------------------
ss_nn_shaders(loma ${SS_SRC}/loma/shaders SS_LOMA_EMBED)

file(GLOB_RECURSE SS_LOMA_SOURCES CONFIGURE_DEPENDS ${SS_SRC}/loma/*.cpp)
list(FILTER SS_LOMA_SOURCES EXCLUDE REGEX "/tests/")

add_library(ss_loma STATIC ${SS_LOMA_SOURCES})
target_link_libraries(ss_loma PUBLIC ss_nn PRIVATE ${SS_LOMA_EMBED})
target_compile_options(ss_loma PRIVATE
    $<$<COMPILE_LANGUAGE:CXX>:${SPLAT_CXX_FLAGS}>)
set_property(TARGET ss_loma PROPERTY CXX_STANDARD 17)

# ---------------------------------------------------------------------------
# ss_flexglue -- FlexGlue's dense descriptor and sparse matcher. Its checkpoint
# is the authors' .pth, read by nn::TorchCheckpoint.
# ---------------------------------------------------------------------------
ss_nn_shaders(flexglue ${SS_SRC}/flexglue/shaders SS_FLEXGLUE_EMBED)

file(GLOB_RECURSE SS_FLEXGLUE_SOURCES CONFIGURE_DEPENDS ${SS_SRC}/flexglue/*.cpp)
list(FILTER SS_FLEXGLUE_SOURCES EXCLUDE REGEX "/tests/")

add_library(ss_flexglue STATIC ${SS_FLEXGLUE_SOURCES})
target_link_libraries(ss_flexglue PUBLIC ss_nn PRIVATE ${SS_FLEXGLUE_EMBED})
target_compile_options(ss_flexglue PRIVATE
    $<$<COMPILE_LANGUAGE:CXX>:${SPLAT_CXX_FLAGS}>)
set_property(TARGET ss_flexglue PROPERTY CXX_STANDARD 17)

# ---------------------------------------------------------------------------
# ss_metric3d -- Metric3D v2 monocular depth and normals
#
# Same shape as ss_aliked: the checkpoint is an ONNX file fetched from the
# onnx-community exports and parsed in process. The general ops it needed --
# tanh / elu / silu, padded average pooling, fractional-scale nearest resize,
# row softmax -- went into nn/shaders. What is here is the RAFT decoder's
# convex upsampler, its GRU blend, and the two places its six-channel state is
# taken apart.
# ---------------------------------------------------------------------------
ss_nn_shaders(metric3d ${SS_SRC}/metric3d/shaders SS_METRIC3D_EMBED)

file(GLOB_RECURSE SS_METRIC3D_SOURCES CONFIGURE_DEPENDS ${SS_SRC}/metric3d/*.cpp)
list(FILTER SS_METRIC3D_SOURCES EXCLUDE REGEX "/tests/")

add_library(ss_metric3d STATIC ${SS_METRIC3D_SOURCES})
target_link_libraries(ss_metric3d PUBLIC ss_nn PRIVATE ${SS_METRIC3D_EMBED})
target_compile_options(ss_metric3d PRIVATE
    $<$<COMPILE_LANGUAGE:CXX>:${SPLAT_CXX_FLAGS}>)
set_property(TARGET ss_metric3d PROPERTY CXX_STANDARD 17)

# ---------------------------------------------------------------------------
# ss_moge -- MoGe-2 / MoGe-3 monocular point maps, normals and a validity mask
#
# The only one of these libraries with NO shaders of its own, hence no
# ss_nn_shaders() edge: the ops it needed were general and went into nn/.
# ---------------------------------------------------------------------------
file(GLOB_RECURSE SS_MOGE_SOURCES CONFIGURE_DEPENDS ${SS_SRC}/moge/*.cpp)
list(FILTER SS_MOGE_SOURCES EXCLUDE REGEX "/tests/")

add_library(ss_moge STATIC ${SS_MOGE_SOURCES})
target_link_libraries(ss_moge PUBLIC ss_nn)
target_compile_options(ss_moge PRIVATE
    $<$<COMPILE_LANGUAGE:CXX>:${SPLAT_CXX_FLAGS}>)
set_property(TARGET ss_moge PROPERTY CXX_STANDARD 17)

# ---------------------------------------------------------------------------
# ss_marigold -- Marigold v2 depth and normals on Qwen-Image-Edit-2509, from
# 4-bit weights streamed to the device. No shaders of its own: the NF4
# expansion and the per-head RMSNorm it needed are general and went into nn/.
# ---------------------------------------------------------------------------
file(GLOB_RECURSE SS_MARIGOLD_SOURCES CONFIGURE_DEPENDS ${SS_SRC}/marigold/*.cpp)
list(FILTER SS_MARIGOLD_SOURCES EXCLUDE REGEX "/tests/")

add_library(ss_marigold STATIC ${SS_MARIGOLD_SOURCES})
target_link_libraries(ss_marigold PUBLIC ss_nn)
target_compile_options(ss_marigold PRIVATE
    $<$<COMPILE_LANGUAGE:CXX>:${SPLAT_CXX_FLAGS}>)
set_property(TARGET ss_marigold PROPERTY CXX_STANDARD 17)

# ---------------------------------------------------------------------------
# ss_roma -- native RoMa v2 inference
# ---------------------------------------------------------------------------
ss_nn_shaders(roma ${SS_SRC}/roma/shaders SS_ROMA_EMBED)
file(GLOB_RECURSE SS_ROMA_SOURCES CONFIGURE_DEPENDS ${SS_SRC}/roma/*.cpp)
list(FILTER SS_ROMA_SOURCES EXCLUDE REGEX "/tests/")
add_library(ss_roma STATIC ${SS_ROMA_SOURCES})
target_link_libraries(ss_roma PUBLIC ss_nn PRIVATE ${SS_ROMA_EMBED})
target_compile_options(ss_roma PRIVATE
    $<$<COMPILE_LANGUAGE:CXX>:${SPLAT_CXX_FLAGS}>)
set_property(TARGET ss_roma PROPERTY CXX_STANDARD 17)

# ---------------------------------------------------------------------------
# ss_blur -- the edge-width blur measure on the device. app/FrameSharpness.cpp
# is the host copy every build has; edge_width_test holds the two together.
# ---------------------------------------------------------------------------
ss_nn_shaders(blur ${SS_SRC}/blur/shaders SS_BLUR_EMBED)
add_library(ss_blur STATIC ${SS_SRC}/blur/EdgeWidthGpu.cpp)
target_link_libraries(ss_blur PUBLIC ss_nn PRIVATE ${SS_BLUR_EMBED})
target_compile_options(ss_blur PRIVATE
    $<$<COMPILE_LANGUAGE:CXX>:${SPLAT_CXX_FLAGS}>)
set_property(TARGET ss_blur PROPERTY CXX_STANDARD 17)

# ---------------------------------------------------------------------------
# ss_scandepth -- a laser scan's depth and normal maps on the device.
# app/ScanDepth.cpp is the host copy every build has, and picks between them;
# scan_depth_gpu_test holds the two together.
# ---------------------------------------------------------------------------
ss_nn_shaders(scandepth ${SS_SRC}/scandepth/shaders SS_SCANDEPTH_EMBED
    ${SS_SRC}/shaders/projection_utils.slang)
add_library(ss_scandepth STATIC ${SS_SRC}/scandepth/ScanDepthGpu.cpp)
target_link_libraries(ss_scandepth PUBLIC ss_nn PRIVATE ${SS_SCANDEPTH_EMBED})
target_compile_options(ss_scandepth PRIVATE
    $<$<COMPILE_LANGUAGE:CXX>:${SPLAT_CXX_FLAGS}>)
set_property(TARGET ss_scandepth PROPERTY CXX_STANDARD 17)

add_executable(scan_depth_gpu_test ${SS_SRC}/scandepth/tests/scan_depth_gpu_test.cpp
                                   ${SS_SRC}/app/ScanDepth.cpp
                                   ${SS_SRC}/data/CameraMath.cpp
                                   ${SS_SRC}/data/SourceCamera.cpp)
target_link_libraries(scan_depth_gpu_test PRIVATE ss_scandepth)
target_compile_definitions(scan_depth_gpu_test PRIVATE SS_HAVE_SCAN_GPU=1)
set_property(TARGET scan_depth_gpu_test PROPERTY CXX_STANDARD 17)
target_compile_options(scan_depth_gpu_test PRIVATE
    $<$<COMPILE_LANGUAGE:CXX>:${SPLAT_CXX_FLAGS}>)

# ---------------------------------------------------------------------------
# ss_lpips -- LPIPS for the eval pass, which reaches it through the hook
# app/EvalLpips.cpp installs: TrainerCore lives in the engine library and
# cannot link this. Its one shader is the per-tap distance.
# ---------------------------------------------------------------------------
ss_nn_shaders(lpips ${SS_SRC}/lpips/shaders SS_LPIPS_EMBED)
file(GLOB SS_LPIPS_SOURCES CONFIGURE_DEPENDS ${SS_SRC}/lpips/*.cpp)
add_library(ss_lpips STATIC ${SS_LPIPS_SOURCES})
target_link_libraries(ss_lpips PUBLIC ss_nn PRIVATE ${SS_LPIPS_EMBED})
target_compile_options(ss_lpips PRIVATE
    $<$<COMPILE_LANGUAGE:CXX>:${SPLAT_CXX_FLAGS}>)
set_property(TARGET ss_lpips PROPERTY CXX_STANDARD 17)

add_executable(edge_width_test ${SS_SRC}/blur/tests/edge_width_test.cpp
                               ${SS_SRC}/app/FrameSharpness.cpp)
target_link_libraries(edge_width_test PRIVATE ss_blur)
target_compile_definitions(edge_width_test PRIVATE SS_HAVE_BLUR_GPU=1)
set_property(TARGET edge_width_test PROPERTY CXX_STANDARD 17)
target_compile_options(edge_width_test PRIVATE
    $<$<COMPILE_LANGUAGE:CXX>:${SPLAT_CXX_FLAGS}>)

# ---------------------------------------------------------------------------
# ss_video -- container demux + VK_KHR_video_decode_*
#
# Gated on SS_ENABLE_PATENTED: H.264 / H.265 / AV1 bitstream parsing is the
# patent-encumbered code in this repository, and a default build leaves it out.
# Everything that uses it falls back to an external ffmpeg, so OFF costs a
# subprocess, not a feature.
# ---------------------------------------------------------------------------
if(SS_ENABLE_PATENTED)
    ss_nn_shaders(video ${SS_SRC}/video/shaders SS_VIDEO_EMBED)

    file(GLOB_RECURSE SS_VIDEO_SOURCES CONFIGURE_DEPENDS
         ${SS_SRC}/video/*.cpp)
    list(FILTER SS_VIDEO_SOURCES EXCLUDE REGEX "/tests/")
    add_library(ss_video STATIC ${SS_VIDEO_SOURCES})
    target_link_libraries(ss_video PUBLIC ss_nn PRIVATE ${SS_VIDEO_EMBED})
    target_compile_options(ss_video PRIVATE
        $<$<COMPILE_LANGUAGE:CXX>:${SPLAT_CXX_FLAGS}>)
    set_property(TARGET ss_video PROPERTY CXX_STANDARD 17)

    file(GLOB SS_VIDEO_TESTS CONFIGURE_DEPENDS ${SS_SRC}/video/tests/*.cpp)
    foreach(test_src ${SS_VIDEO_TESTS})
        get_filename_component(test_name ${test_src} NAME_WE)
        add_executable(${test_name} ${test_src})
        if(test_name STREQUAL "hevc_sps_crop_test")
            target_include_directories(${test_name} PRIVATE ${SS_SRC})
            enable_testing()
            add_test(NAME ${test_name} COMMAND ${test_name})
            set_tests_properties(${test_name} PROPERTIES LABELS "cpu;headless")
        else()
            target_link_libraries(${test_name} PRIVATE ss_video)
        endif()
        if(test_name MATCHES "^security_")
            enable_testing()
            add_test(NAME ${test_name} COMMAND ${test_name})
            set_tests_properties(${test_name} PROPERTIES LABELS "cpu;headless" TIMEOUT 60)
        endif()
        set_property(TARGET ${test_name} PROPERTY CXX_STANDARD 17)
        target_compile_options(${test_name} PRIVATE
            $<$<COMPILE_LANGUAGE:CXX>:${SPLAT_CXX_FLAGS}>)
    endforeach()
endif()

# ---------------------------------------------------------------------------
# Tests -- one executable per file, as in src/backend/tests/
# ---------------------------------------------------------------------------
file(GLOB SS_NN_TESTS CONFIGURE_DEPENDS
     ${SS_SRC}/nn/tests/*.cpp ${SS_SRC}/sam/tests/*.cpp
     ${SS_SRC}/aliked/tests/*.cpp ${SS_SRC}/loma/tests/*.cpp
     ${SS_SRC}/flexglue/tests/*.cpp ${SS_SRC}/metric3d/tests/*.cpp
     ${SS_SRC}/moge/tests/*.cpp ${SS_SRC}/marigold/tests/*.cpp
     ${SS_SRC}/birefnet/tests/*.cpp ${SS_SRC}/ssnet/tests/*.cpp
     ${SS_SRC}/gdino/tests/*.cpp ${SS_SRC}/roma/tests/*.cpp
     ${SS_SRC}/lpips/tests/*.cpp)
foreach(test_src ${SS_NN_TESTS})
    get_filename_component(test_name ${test_src} NAME_WE)
    add_executable(${test_name} ${test_src})
    # Every test links every library above it: the four are small, and one
    # rule here beats a per-directory list that drifts.
    target_link_libraries(${test_name} PRIVATE ss_sam ss_aliked ss_loma ss_metric3d
                                               ss_moge ss_marigold ss_roma ss_lpips
                                               ss_flexglue ss_ssnet)
    set_property(TARGET ${test_name} PROPERTY CXX_STANDARD 17)
    target_compile_definitions(${test_name} PRIVATE SS_REPO_ROOT="${SS_ROOT}")
    target_compile_options(${test_name} PRIVATE
        $<$<COMPILE_LANGUAGE:CXX>:${SPLAT_CXX_FLAGS}>)
endforeach()

# These tests reach outside the inference layer: the app's path logic, gui.conf
# and the GUI's download queue entry.
foreach(t settings_path_test fetch_cache_test)
    if(TARGET ${t})
        target_link_libraries(${t} PRIVATE ss_license ss_i18n)
    endif()
endforeach()
if(TARGET settings_path_test)
    target_sources(settings_path_test PRIVATE ${SS_SRC}/app/AppPaths.cpp)
endif()
