#pragma once

// Xlib's default error handler exits the process. A monitor that leaves or
// returns while GLFW polls RandR -- a KVM switch, a display waking -- fails
// the query with BadRRCrtc, and the window vanished mid-run (issue #509).

namespace gui {

// After glfwInit(). On X11, protocol errors are logged to stderr instead of
// ending the process; a lost connection stays fatal. No-op elsewhere.
void make_x11_errors_nonfatal();

}  // namespace gui
