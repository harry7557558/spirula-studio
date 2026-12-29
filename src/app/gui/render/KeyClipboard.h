#pragma once

#include "app/gui/render/RenderProject.h"
#include "app/gui/render/Trajectory.h"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace gui::render {

// Give a key a lens of its own where its neighbours no longer lead to `shown`.
inline std::vector<uint8_t> keep_lenses(RenderProject& p, const std::vector<Lens>& shown) {
    std::vector<uint8_t> given(p.keys.size(), 0);
    auto alike = [](double a, double b) { return std::fabs(a - b) <= 1e-6 * std::max(std::fabs(a), 1.0); };
    for (bool again = true; again;) {
        again = false;
        for (size_t i = 0; i < p.keys.size(); ++i) {
            if (p.keys[i].own_lens) continue;
            const Lens a = p.lens_at((int)i), &b = shown[i];
            bool same = a.projection == b.projection && a.tier == b.tier && alike(a.focal, b.focal) &&
                        alike(a.ortho_distance, b.ortho_distance);
            for (int d = 0; d < kLensCoeffs; ++d) same = same && alike(a.dist[d], b.dist[d]);
            if (same) continue;
            p.keys[i].own_lens = true;
            p.keys[i].lens = b;
            given[i] = 1;
            again = true;
        }
    }
    return given;
}

struct KeyClipboard {
    enum class Action { Ask, Replace, Insert };
    enum class Result { Applied, Conflict, MissingSource, Empty };
    std::vector<Keyframe> keys;
    std::vector<std::string> paths;

    // The lenses a cut gave the keys left, and the project it left them in.
    std::vector<uint8_t> promoted;
    std::string promoted_lens_state;
    double cut_start = 0;

    static std::vector<double> visible_times(const RenderProject& p) {
        if (p.motion.constant_speed) return Trajectory(p).key_times();
        return {};
    }

    bool copy(const RenderProject& p, const std::vector<uint8_t>& selected) {
        const auto times = visible_times(p);
        std::vector<Keyframe> batch;
        for (size_t i = 0; i < p.keys.size() && i < selected.size(); ++i) {
            if (!selected[i]) continue;
            batch.push_back(p.keys[i]);
            if (i < times.size()) batch.back().time = times[i];
            if (!batch.back().own_lens) batch.back().lens = p.lens_at((int)i);
        }
        if (batch.empty()) return false;
        promoted_lens_state.clear();
        const double start = cut_start = batch.front().time;
        for (auto& key : batch) key.time -= start;
        keys = std::move(batch);
        paths.clear();
        for (const auto& source : p.sources) paths.push_back(source.path);
        return true;
    }

    Result paste(RenderProject& p, double at, std::vector<uint8_t>& selected, Action action) const {
        if (keys.empty() || !std::isfinite(at) || at < 0) return Result::Empty;
        auto batch = keys;
        for (auto& key : batch) {
            key.time += at;
            for (auto& look : key.looks) {
                if (look.source < 0 || look.source >= (int)paths.size()) return Result::MissingSource;
                const auto& path = paths[(size_t)look.source];
                if (look.source < (int)p.sources.size() && p.sources[(size_t)look.source].path == path) continue;
                auto match = std::find_if(p.sources.begin(), p.sources.end(),
                    [&](const Source& s) { return s.path == path; });
                if (match == p.sources.end()) return Result::MissingSource;
                look.source = (int)(match - p.sources.begin());
            }
            update_aim(key, p.up);
        }
        const auto times = visible_times(p);
        const double frame = 1.0 / std::max(p.output.fps, 1.0);
        const double tolerance = frame * 0.5 + 1e-9;
        auto overlaps = [&](double time) {
            auto it = std::lower_bound(batch.begin(), batch.end(), time - tolerance,
                [](const Keyframe& key, double t) { return key.time < t; });
            return it != batch.end() && it->time <= time + tolerance;
        };
        std::vector<Keyframe> merged;
        std::vector<Lens> shown;
        std::vector<uint8_t> mask;
        const double gap = keys.size() == 1 ? 1.0 : keys.back().time + frame;
        const bool restore_lens = !promoted_lens_state.empty() && at == cut_start &&
                                  project_to_json(p) == promoted_lens_state;
        size_t next = 0;
        auto emit = [&] {
            shown.push_back(batch[next].lens);
            merged.push_back(batch[next++]);
            mask.push_back(1);
        };
        for (size_t i = 0; i < p.keys.size(); ++i) {
            auto old = p.keys[i];
            if (i < times.size()) old.time = times[i];
            if (restore_lens && i < promoted.size() && promoted[i]) old.own_lens = false;
            if (action == Action::Insert && old.time >= at - tolerance)
                old.time = std::max(at, old.time) + gap;
            else if (overlaps(old.time)) {
                if (action == Action::Ask) return Result::Conflict;
                continue;
            }
            while (next < batch.size() && batch[next].time < old.time) emit();
            merged.push_back(std::move(old));
            shown.push_back(p.lens_at((int)i));
            mask.push_back(0);
        }
        while (next < batch.size()) emit();
        merged.front().own_lens = true;
        if (action == Action::Insert) {
            for (auto& shot : p.shots)
                if (shot.start > 0 && shot.start >= at - tolerance)
                    shot.start = std::max(at, shot.start) + gap;
        }
        p.motion.constant_speed = false;
        p.keys = std::move(merged);
        keep_lenses(p, shown);
        selected = std::move(mask);
        return Result::Applied;
    }
};

}  // namespace gui::render
