#pragma once

// What the desktop asks of the interface's look.

struct GLFWwindow;

namespace gui {

// macOS: the title bar in the window frame's colour `r g b`, so it and the
// menu bar under it read as one band. Nothing elsewhere.
void match_title_bar(GLFWwindow* window, float r, float g, float b);

// The user has asked the system for less motion: macOS's Reduce motion,
// Windows' "Show animations" switched off. Always false on Linux.
bool system_reduce_motion();

}  // namespace gui
