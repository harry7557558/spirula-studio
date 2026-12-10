// X11Errors.cpp -- see X11Errors.h.

#include "app/gui/X11Errors.h"

#if !defined(_WIN32) && !defined(__APPLE__) && __has_include(<X11/Xlib.h>)
#define SS_X11_ERRORS 1
#include <GLFW/glfw3.h>
#include <X11/Xlib.h>
#include <dlfcn.h>

#include <cstdio>
#endif

namespace gui {

#ifdef SS_X11_ERRORS

namespace {

using SetErrorHandler = XErrorHandler (*)(XErrorHandler);
using GetErrorText = int (*)(Display*, int, char*, int);

GetErrorText g_error_text = nullptr;

int log_x11_error(Display* display, XErrorEvent* e) {
    char text[128] = "";
    if (g_error_text) g_error_text(display, e->error_code, text, sizeof text);
    std::fprintf(stderr, "[x11] ignored error %d %s (request %d.%d)\n",
                 e->error_code, text, e->request_code, e->minor_code);
    return 0;
}

}  // namespace

void make_x11_errors_nonfatal() {
    if (glfwGetPlatform() != GLFW_PLATFORM_X11) return;
    // The copy GLFW loaded: the binary itself must not need libX11 to start.
    // Never closed, as the handler calls back into it.
    void* x11 = dlopen("libX11.so.6", RTLD_LAZY | RTLD_NOLOAD);
    if (!x11) return;
    g_error_text = reinterpret_cast<GetErrorText>(dlsym(x11, "XGetErrorText"));
    if (auto set = reinterpret_cast<SetErrorHandler>(dlsym(x11, "XSetErrorHandler")))
        set(log_x11_error);
}

#else

void make_x11_errors_nonfatal() {}

#endif

}  // namespace gui
