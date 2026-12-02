#pragma once

// Linux: the desktop entry that gives the window its dock icon. GLFW cannot
// set a Wayland window's icon, so the shell finds it through <app id>.desktop,
// and the release is a bare binary with no installer to put one there.

#include <string>

namespace gui {

// The Wayland app ID and X11 class the window is created with, and the name
// of the entry the shell matches them against.
inline constexpr const char* kDesktopAppId = "spirula-studio";

// Points $XDG_DATA_HOME/applications/<id>.desktop at this binary and the icon
// of `design` (Artwork.h), unless someone else's entry is there; the icon is
// written either way, as a customized entry still names it. No-op off Linux.
void register_desktop_entry(int design);

// An entry without this key was written by hand or by a package, and is not ours.
inline constexpr const char* kDesktopGeneratedKey = "X-Spirula-Generated";

// Whether `text` sets the key to true in its [Desktop Entry] group. The same
// text in a comment, another group or a longer value does not count.
inline bool desktop_entry_generated(const std::string& text) {
    bool in_entry = false;
    for (size_t begin = 0; begin < text.size();) {
        size_t end = text.find('\n', begin);
        if (end == std::string::npos) end = text.size();
        std::string line = text.substr(begin, end - begin);
        begin = end + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) line.pop_back();
        if (line.empty() || line[0] == '#') continue;
        if (line[0] == '[') { in_entry = line == "[Desktop Entry]"; continue; }
        const size_t equals = line.find('=');
        if (!in_entry || equals == std::string::npos) continue;
        // The specification ignores spaces around the equals sign.
        std::string key = line.substr(0, equals), value = line.substr(equals + 1);
        while (!key.empty() && (key.back() == ' ' || key.back() == '\t')) key.pop_back();
        value.erase(0, value.find_first_not_of(" \t"));
        if (key == kDesktopGeneratedKey && value == "true") return true;
    }
    return false;
}

}  // namespace gui
