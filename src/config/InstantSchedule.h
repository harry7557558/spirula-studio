#pragma once

#include <algorithm>
#include <array>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace spirula {

// Landmarks from InstantGS expressed in global optimizer steps.
struct InstantSchedule {
    static constexpr int max_sh_degree = 3;
    bool enabled;
    int steps;

    InstantSchedule(const std::string& strategy, int total)
        : enabled(strategy == "instantgs"), steps(std::max(1, total)) {}

    int at(int landmark) const {
        constexpr int length = 1000;
        return int((int64_t(steps) * landmark + length / 2) / length);
    }
    static bool use_ssim3(int step, int total) {
        return step < int64_t(total) * 7 / 10;
    }
    bool long_run() const { return steps >= 4000; }
    int full_resolution() const {
        return at(long_run() ? 350 : 600);
    }
    int frequency_period() const {
        if (!long_run()) return std::max(1, at(20));
        // Bound the number of probes per structure window for the 16-bit GPU counters.
        return std::max(40, 1 + (steps - 1) / 2500);
    }
    int structure_end() const { return at(600); }
    int split_end() const { return at(long_run() ? 975 : 700); }
    int ema_start() const { return at(long_run() ? 980 : 750); }

    bool axis_split(int step, int every, int start) const {
        if (long_run()) return every > 0 && step > start && step < split_end() && step % every == 0;
        const int period = std::clamp(at(40), 1, 80);
        return step >= 2 * period && step < split_end() && step % period == 0;
    }

    static double budget_pressure(int64_t count, int64_t capacity) {
        return std::clamp(5.0 * count / std::max<int64_t>(1, capacity) - 4.0, 0.0, 1.0);
    }
    std::array<int, 3> sh_steps() const {
        return {at(150), at(350), at(550)};
    }
    using Stages = std::vector<std::pair<int64_t, int>>;

    Stages resolution(int short_side) const {
        Stages stages;
        auto add = [&](int step, int divisor) {
            if (divisor > 1 && short_side < 32 * divisor) return;
            if (!stages.empty() && stages.back().first == step) stages.pop_back();
            stages.emplace_back(step, divisor);
        };
        add(0, 4);
        add(at(long_run() ? 200 : 400), 2);
        add(std::min(steps - 1, full_resolution()), 1);
        stages.front().first = 0;
        return stages;
    }

    // One dense index per view and splat, plus a counter outside the map.
    static constexpr uint64_t max_index_bytes = 256ull << 20;
    static int projection_batch_limit(int capacity, uint64_t bytes = max_index_bytes) {
        const uint64_t row = sizeof(uint32_t) * uint64_t(std::max(1, capacity));
        return int(std::clamp<uint64_t>(bytes / row, 1, 8));
    }

    // Peak estimate in bytes, calibrated on dense scenes before allocating the model.
    static int memory_batch_limit(uint64_t available, int capacity, int degree, int64_t pixels, int views = 1) {
        // Two scale moment buffers, 18 extra bytes per row, including storage growth.
        constexpr double scale_moments = 2.0 * 18 * 1.5;
        constexpr double detail_history = 2.0 * 16 * 1.5;
        const double fixed = 2.0 * (1ull << 30) +
            (1536.0 + scale_moments + detail_history + 12.0 * degree * (degree + 2)) * capacity;
        const double per_view = 124.0 * capacity + 256.0 * pixels;
        const double gradient = (61.0 + 12.0 * degree * (degree + 2)) * capacity;
        for (int batch = 8; batch > 1; --batch) {
            const double remaining = available - fixed - per_view * batch - (views > batch ? gradient : 0.);
            const auto budget = std::clamp(remaining, 0., double(max_index_bytes));
            if (projection_batch_limit(capacity, uint64_t(budget)) >= batch) return batch;
        }
        return 1;
    }

    // Avoid a separate draw for one camera without rounding larger tails down.
    static int aligned_batch(int target, int pass_limit) {
        if (pass_limit > 1 && target > pass_limit && target % pass_limit == 1)
            return target - 1;
        return target;
    }

    // Estimate coverage before budgeting the physical passes.
    Stages batches(int64_t views, int limit, bool warped, int epoch_batch, bool fisheye = false,
                   bool adaptive = false) const {
        if (!adaptive) {
            const int target = std::min({epoch_batch, limit > 0 ? limit : 32, 32});
            return {{0, warped ? 1 : int(std::max<int64_t>(1, std::min<int64_t>(target, views)))}};
        }
        const int coverage = long_run() ? std::clamp(epoch_batch, 1, 8) : 1;
        int peak = views < 256 ? 2 : 4;
        peak = std::max(peak, coverage);
        if (warped) peak = 1;
        if (limit > 0) peak = std::min(peak, limit);
        peak = int(std::min<int64_t>(std::max<int64_t>(views, 1), peak));
        // Six passes per stage do not guarantee enough observations between splits.
        if (adaptive && coverage > 4 && peak > 1) {
            Stages stages;
            auto stage = [&](int start, int end, int target) {
                const int span = std::max(1, end - start);
                const int needed = int(std::min<int64_t>(8, (6 * views + span - 1) / span));
                peak = std::min(peak, std::max(target, needed));
                if (stages.empty() || stages.back().second != peak)
                    stages.emplace_back(start, peak);
            };
            const int middle = fisheye ? at(200) : full_resolution();
            stage(0, at(200), 4);
            stage(middle, structure_end(), 3);
            stage(structure_end(), steps, 2);
            return stages;
        }
        const bool wide_run = fisheye && long_run();
        const int tail = std::min(peak, wide_run ? coverage : std::max(coverage, views >= 256 ? 2 : 1));
        const int change = at(wide_run ? 200 : 600);
        if (tail == peak || change >= steps) return {{0, peak}};
        if (change == 0) return {{0, tail}};
        return {{0, peak}, {change, tail}};
    }
};

inline int scheduled_sh_degree(int step, int every, const std::array<int, 3>& changes) {
    if (every > 0 || changes.back() < 0) return step / std::max(every, 1);
    return int(std::upper_bound(changes.begin(), changes.end(), step) - changes.begin());
}
}  // namespace spirula
