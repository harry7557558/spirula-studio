// SystemLook.cpp -- see SystemLook.h.

#include "app/gui/SystemLook.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace gui {

#ifdef __APPLE__
bool mac_reduce_motion();   // NativeDialogMac.mm
#endif

bool system_reduce_motion() {
#if defined(_WIN32)
    BOOL animate = TRUE;
    if (!SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animate, 0)) return false;
    return !animate;
#elif defined(__APPLE__)
    return mac_reduce_motion();
#else
    return false;
#endif
}

}  // namespace gui
