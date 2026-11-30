#pragma once

// Brief notes in the corner when work ends, and the list of them that the
// status bar's Activity button opens.

#include "imgui.h"

#include <cstdint>
#include <deque>
#include <functional>
#include <string>

namespace gui {

class Toasts {
public:
    enum class Kind { Done, Error };
    struct Note {
        uint64_t id = 0;
        Kind kind = Kind::Done;
        std::string title, detail;
        std::string when;               // "14:32"
        std::function<void()> open;     // where a click on it goes; may be empty
        std::string path;               // what it made, to show in its folder; may be empty
        double until = 0.0;             // ImGui time it starts to leave
        float slide = 1.0f, alpha = 0.0f, height = 0.0f;
        bool leaving = false;
    };

    void push(Kind kind, std::string title, std::string detail = {},
              std::function<void()> open = {}, std::string path = {});
    // The live ones, stacked upward from `corner`, the bottom right.
    void draw(ImVec2 corner);

    // Newest first.
    const std::deque<Note>& history() const { return _history; }
    int unseen() const { return _unseen; }
    void mark_seen() { _unseen = 0; }

private:
    std::deque<Note> _live, _history;
    uint64_t _next = 1;
    int _unseen = 0;
};

}  // namespace gui
