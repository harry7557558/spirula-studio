#pragma once

#include "config/InstantSchedule.h"
#include "training/optimizer.h"
#include <cmath>

namespace instantgs {

inline float splitOpacity(const std::array<float,3>& k, int step) {
    const int warmup = int(k[2]);
    const float t = warmup > 0 ? std::min(1.f,float(step)/warmup) : 1.f;
    return k[0] + t * (k[1]-k[0]);
}

class Refinement {
    bool enabled;
    double progress;

public:
    Refinement(const spirula::InstantSchedule& plan, bool detail, bool full)
        : enabled(detail && plan.long_run()), progress(enabled && full ? 1. : 0.) {}

    void advance(const spirula::InstantSchedule& plan, int step, int count, int capacity) {
        if (!enabled || progress >= 1.) return;
        const double pressure = plan.budget_pressure(count, capacity);
        const double start = plan.full_resolution() - pressure * plan.at(150);
        const double target = (step - start) / plan.at(400);
        // A split can fill the budget in one step. Ease into smaller updates and never undo them on prune.
        progress = std::clamp(target, progress, std::min(1., progress + 1. / plan.at(50)));
    }

    double strength() const { return progress; }

    static float nextWeight(float weight, float minimum, float maximum, int dead, int n, float fraction) {
        if (dead < 0 || n <= 0 || fraction <= 0.f || maximum <= 0.f) return weight;
        const float ratio = float(dead) / n;
        const float factor = ratio > fraction ? std::max(.5f, std::sqrt(fraction / ratio)) : 1.1f;
        return std::clamp(weight * factor, std::min(minimum, maximum), maximum);
    }

    bool sample(int) const { return enabled; }

    float dcEpsilon(float base) const {
        return base * float(std::pow(.1, progress));
    }

    AdamStepRates rates(const MainAdamSteps& adam, const spirula::InstantSchedule& plan,
                        int step, int64_t reset) const {
        auto r = adam.ratesAt(step, reset);
        if (!enabled) return r;
        const double growth = 1. - progress;
        const double ramp = std::clamp((step - plan.at(200)) / double(plan.at(150)), 0., 1.);
        r.step_sizes[ADAM::kDc] *= float(std::lerp(1., .5 + .25*ramp, growth));
        return r;
    }
};

} // namespace instantgs
