#pragma once

// What the desktop asks of the interface's look.

namespace gui {

// The user has asked the system for less motion: macOS's Reduce motion,
// Windows' "Show animations" switched off. Always false on Linux.
bool system_reduce_motion();

}  // namespace gui
