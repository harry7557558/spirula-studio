#pragma once

// A current OpenGL 3.2-core context with nothing on screen, for renders with
// no window (`spirula render`). Everything draws into its own FBOs, so the
// context needs no surface; today it is a hidden GLFW window, which needs a
// display. A display-less backend (EGL) would be another create() path.

#include <memory>
#include <string>

namespace gui::render {

class HeadlessGl {
public:
    // Current on the calling thread, glx's loader pointed at it; null with
    // `err` set when no context can be made.
    static std::unique_ptr<HeadlessGl> create(std::string& err);
    ~HeadlessGl();
    HeadlessGl(const HeadlessGl&) = delete;
    HeadlessGl& operator=(const HeadlessGl&) = delete;

private:
    HeadlessGl() = default;
    void* _window = nullptr;
};

}  // namespace gui::render
