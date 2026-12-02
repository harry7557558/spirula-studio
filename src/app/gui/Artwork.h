#pragma once

// The icon and banner designs built into the GUI: rainbow, the default, then
// the ones ss_embed_artwork() lists in cmake/SsApps.cmake. Settings picks one
// of each, and gui.conf keeps them by id.

#include <cstddef>
#include <string>

struct GLFWwindow;

namespace gui {

struct Artwork {
    const char* id;               // what gui.conf stores; never translated
    const unsigned char* icon;    // PNG, square, its corners rounded by alpha
    size_t icon_size;
    const unsigned char* banner;  // PNG or JPEG, 1600 x 480
    size_t banner_size;
};

int artwork_count();
// Clamped: an index past the end is the last design.
Artwork artwork(int i);
// The design called `id`, or 0 when this build leaves it out.
int artwork_index(const std::string& id);
// What Settings calls it, in the current language.
const char* artwork_name(int i);
// The design gui.conf names under `key`, for use before GuiApp reads the file.
int saved_artwork(const char* key);

// Made on first use and kept until the context goes; 0 if decoding failed.
unsigned artwork_icon_texture(int i);
unsigned artwork_banner_texture(int i, int* w, int* h);
// The banner at a quarter of its width, for the picture of it in Settings.
unsigned artwork_banner_thumb(int i);

// The window's own icon, where the platform lets a running window change
// it: X11 and Windows. Rainbow on Windows is the executable's icon resource.
// Null is the window of the current GL context.
void set_window_icon(GLFWwindow* window, int i);

}  // namespace gui
