#include "app/gui/CursorZoom.h"

#include <cmath>
#include <cstdio>

static bool close_to(float a, float b) { return std::fabs(a - b) < 1e-5f; }

int main() {
    int failures = 0;
    auto check = [&](bool ok, const char* name) {
        std::printf("%s %s\n", ok ? "ok" : "FAIL", name);
        failures += !ok;
    };

    const float forward[3] = {0, 0, -1};
    const float ray[3] = {0.6f, 0, -0.8f};
    const float old_pos[3] = {0, 0, 10};
    float pos[3] = {0, 0, 8}, target[3] = {0, 0, 0};
    gui::cursor_zoom_perspective(pos, target, old_pos, forward, ray);
    check(close_to(pos[0], 1.2f) && close_to(pos[2], 8.4f), "dolly follows cursor ray");
    check(close_to(target[0], 1.2f) && close_to(target[2], 0.4f), "orbit distance is preserved");
    const float moved_pos[3] = {pos[0], pos[1], pos[2]};
    pos[2] += 2;
    gui::cursor_zoom_perspective(pos, target, moved_pos, forward, ray);
    check(close_to(pos[0], 0) && close_to(pos[2], 10) && close_to(target[0], 0) &&
          close_to(target[2], 0), "opposite dolly restores the view");

    const float right[3] = {0, 1, 0}, up[3] = {0, 0, 1};
    float ortho_pos[3] = {5, 0, 0}, ortho_target[3] = {0, 0, 0};
    gui::cursor_zoom_ortho(ortho_pos, ortho_target, right, up, 4, -2, 0.5f);
    check(close_to(ortho_pos[1], 2) && close_to(ortho_pos[2], 1) &&
          close_to(ortho_target[1], 2) && close_to(ortho_target[2], 1),
          "orthographic cursor offset follows camera axes");
    gui::cursor_zoom_ortho(ortho_pos, ortho_target, right, up, 2, -1, 2.0f);
    check(close_to(ortho_pos[1], 0) && close_to(ortho_pos[2], 0) &&
          close_to(ortho_target[1], 0) && close_to(ortho_target[2], 0),
          "orthographic zoom is reversible");
    return failures ? 1 : 0;
}
