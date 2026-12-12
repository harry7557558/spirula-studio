# LibRaw (LGPL-2.1 / CDDL-1.0), the optional reader of camera RAW files
# (src/core/RawImage.cpp, docs/notes/raw.md).
#
# SS_LIBRAW = AUTO (default): used when found. ON: found or the configure
# fails. OFF: never. Without it a RAW file is refused with a message saying so.
#
# Leaves ss_libraw behind, an INTERFACE target every library that compiles
# RawImage.cpp links: it carries SS_HAVE_LIBRAW=0|1 and, when found, LibRaw.
# Linked dynamically, so the LGPL relinking right stays with the user.

set(SS_LIBRAW AUTO CACHE STRING "Read camera RAW files through LibRaw: AUTO, ON or OFF")
set_property(CACHE SS_LIBRAW PROPERTY STRINGS AUTO ON OFF)
if(NOT SS_LIBRAW MATCHES "^(AUTO|ON|OFF)$")
    message(FATAL_ERROR "SS_LIBRAW must be AUTO, ON or OFF, got '${SS_LIBRAW}'")
endif()

add_library(ss_libraw INTERFACE)
set(_ss_libraw_found FALSE)

if(NOT SS_LIBRAW STREQUAL "OFF")
    # libraw_r is the build meant for several threads decoding at once.
    find_package(PkgConfig QUIET)
    if(PkgConfig_FOUND)
        pkg_check_modules(SS_LIBRAW_PC QUIET IMPORTED_TARGET libraw_r)
        if(NOT SS_LIBRAW_PC_FOUND)
            pkg_check_modules(SS_LIBRAW_PC QUIET IMPORTED_TARGET libraw)
        endif()
    endif()
    if(SS_LIBRAW_PC_FOUND)
        target_link_libraries(ss_libraw INTERFACE PkgConfig::SS_LIBRAW_PC)
        set(_ss_libraw_found TRUE)
    else()
        find_path(SS_LIBRAW_INCLUDE_DIR libraw/libraw.h)
        find_library(SS_LIBRAW_LIBRARY NAMES raw_r raw)
        if(SS_LIBRAW_INCLUDE_DIR AND SS_LIBRAW_LIBRARY)
            target_include_directories(ss_libraw INTERFACE ${SS_LIBRAW_INCLUDE_DIR})
            target_link_libraries(ss_libraw INTERFACE ${SS_LIBRAW_LIBRARY})
            set(_ss_libraw_found TRUE)
        endif()
    endif()
    if(SS_LIBRAW STREQUAL "ON" AND NOT _ss_libraw_found)
        message(FATAL_ERROR "SS_LIBRAW=ON, but LibRaw (libraw/libraw.h) was not found")
    endif()
endif()

if(_ss_libraw_found)
    message(STATUS "LibRaw found: camera RAW files are read")
    target_compile_definitions(ss_libraw INTERFACE SS_HAVE_LIBRAW=1)
else()
    message(STATUS "No LibRaw: camera RAW files are refused")
    target_compile_definitions(ss_libraw INTERFACE SS_HAVE_LIBRAW=0)
endif()
