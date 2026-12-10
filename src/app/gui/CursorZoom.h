#pragma once

#include <cmath>

namespace gui {

// Redirect a completed dolly along the cursor ray, carrying the orbit pivot.
inline void cursor_zoom_perspective(float pos[3], float target[3], const float old_pos[3],
                                    const float forward[3], const float ray[3]) {
    float delta[3], length2 = 0.0f, along = 0.0f;
    for (int i = 0; i < 3; i++) {
        delta[i] = pos[i] - old_pos[i];
        length2 += delta[i] * delta[i];
        along += delta[i] * forward[i];
    }
    if (!(length2 > 0.0f) || along == 0.0f) return;
    const float distance = std::copysign(std::sqrt(length2), along);
    for (int i = 0; i < 3; i++) {
        const float shift = distance * ray[i] - delta[i];
        pos[i] += shift;
        target[i] += shift;
    }
}

// The offset is measured in world units on the old orthographic image plane.
inline void cursor_zoom_ortho(float pos[3], float target[3], const float right[3],
                              const float up[3], float u, float v, float scale) {
    for (int i = 0; i < 3; i++) {
        const float shift = (1.0f - scale) * (right[i] * u - up[i] * v);
        pos[i] += shift;
        target[i] += shift;
    }
}

}  // namespace gui
