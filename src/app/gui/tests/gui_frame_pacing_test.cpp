#include "app/gui/FramePacing.h"

#include <cmath>
#include <cstdio>

namespace {

bool check(const char* name, double wait, double expected) {
    const bool ok = std::abs(wait - expected) < 1e-9;
    std::printf("%s %s: %.3f ms (expected %.3f ms)\n",
                ok ? "PASS" : "FAIL", name, wait * 1000.0, expected * 1000.0);
    return ok;
}

}  // namespace

int main() {
    constexpr double start = 10.0, elapsed = 0.005;
    constexpr double idle_wait = 1.0 / 15.0 - elapsed;
    constexpr double busy_wait = 1.0 / 60.0 - elapsed;
    const struct {
        const char* name;
        double expected;
        bool input = true, busy = false, iconified = false, visible = true;
        bool training = false, rendering = false, newly_iconified = false;
    } cases[] = {
        {"visible idle, input", 0.0},
        {"visible idle, no input", idle_wait, false},
        {"visible idle, training", idle_wait, true, false, false, true, true},
        {"visible idle, render work", idle_wait, true, false, false, true, false, true},
        {"busy frame", busy_wait, true, true},
        {"minimized frame", 1.0 / 10.0 - elapsed, true, false, true},
        {"hidden frame", idle_wait, true, false, false, false},
        {"minimized during wait", idle_wait, true, false, false, true, false, false, true},
    };
    bool ok = true;
    for (const auto& c : cases) {
        gui::FramePacing pace;
        pace.schedule(start, c.busy, c.iconified, c.visible);
        pace.begin_wait();
        if (c.input) pace.note_input();
        const double wait = pace.wait_time(start + elapsed, [&] {
            return !c.training && !c.rendering && !c.newly_iconified;
        });
        ok &= check(c.name, wait, c.expected);
    }

    gui::FramePacing pace;
    pace.schedule(start, false, false, true);
    pace.begin_wait();
    pace.note_input();
    const auto can_wake = [] { return true; };
    const double wake = start + elapsed;
    if (pace.wait_time(wake, can_wake) == 0.0) {
        pace.schedule(wake, false, false, true);
        pace.begin_wait();
        pace.note_input();
        ok &= check("follow-up input remains capped", pace.wait_time(wake + elapsed, can_wake), busy_wait);
        pace.schedule(wake + 1.0, false, false, true);
        pace.begin_wait();
        ok &= check("spent input does not wake again", pace.wait_time(wake + 1.0 + elapsed, can_wake), idle_wait);
    }
    return ok ? 0 : 1;
}
