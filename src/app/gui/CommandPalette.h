#pragma once

// Cmd/Ctrl+K: the commands of the menus and the rail, and the recent list,
// behind one search field. GuiApp builds the entries; this draws and filters.

#include "app/gui/Icons.h"

#include "imgui.h"

#include <functional>
#include <string>
#include <vector>

namespace gui {

struct PaletteEntry {
    std::string name;          // as shown, in the interface language
    std::string also;          // matched as well: the English name, a path
    std::string note;          // dim, on the right: a kind
    Icon icon = Icon::Dots;
    ImGuiKeyChord chord = 0;   // shown as key caps on the right
    bool checked = false;      // a toggle that is on
    bool enabled = true;
    bool recent = false;       // listed under Recent
    std::function<void()> run;
};

class CommandPalette {
public:
    void open() { _want_open = true; }
    bool active() const { return _want_open || _open; }
    // Runs the chosen entry once the palette has closed.
    void draw(const std::vector<PaletteEntry>& entries);

private:
    bool _want_open = false, _open = false, _focus = false, _scroll = false;
    std::string _query;
    int _sel = 0;
};

// "⇧⌘O" on macOS, "Ctrl+Shift+O" elsewhere.
std::string chord_label(ImGuiKeyChord chord);
// ImGui's Ctrl alone, for a sentence: "⌘" on macOS, "Ctrl" elsewhere.
std::string ctrl_key_label();

}  // namespace gui
