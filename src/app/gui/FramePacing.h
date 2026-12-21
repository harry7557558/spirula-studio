#pragma once

namespace gui {

// At 144 Hz, vsync alone cost a running trainer about half the GPU.
class FramePacing {
public:
    void begin_wait() { _input = false; }
    void note_input() { _input = true; }

    template <class CanWake>
    double wait_time(double now, const CanWake& can_wake) {
        const double wait = _next_frame - now;
        if (wait > 0.0 && _visible_idle && _input && can_wake()) {
            _busy_until = now + kBusyHoldSeconds;
            return 0.0;
        }
        return wait;
    }

    void schedule(double now, bool busy, bool iconified, bool visible) {
        if (busy) _busy_until = now + kBusyHoldSeconds;
        const bool idle = now >= _busy_until;
        _visible_idle = idle && visible && !iconified;
        _next_frame = now + 1.0 / (iconified ? kFpsIconified : idle ? kFpsIdle : kFpsBusy);
    }

private:
    static constexpr double kFpsBusy = 60.0;
    static constexpr double kFpsIdle = 15.0;
    static constexpr double kFpsIconified = 10.0;
    static constexpr double kBusyHoldSeconds = 0.5;
    double _next_frame = 0.0, _busy_until = 0.0;
    bool _visible_idle = false, _input = false;
};

}  // namespace gui
