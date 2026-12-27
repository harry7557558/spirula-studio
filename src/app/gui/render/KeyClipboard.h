#pragma once

#include "app/gui/render/RenderProject.h"
#include <algorithm>
#include <cmath>
#include <cstdint>

namespace gui::render {

struct KeyClipboard {
    enum class Action { Ask, Replace, Insert };
    enum class Result { Applied, Conflict, MissingSource, Empty };
    std::vector<Keyframe> keys;
    std::vector<std::string> paths;

    bool copy(const RenderProject& p, const std::vector<uint8_t>& selected) {
        std::vector<Keyframe> batch;
        for (size_t i = 0; i < p.keys.size() && i < selected.size(); ++i) {
            if (!selected[i]) continue;
            batch.push_back(p.keys[i]);
            if (!batch.back().own_lens) batch.back().lens = p.lens_at((int)i);
        }
        if (batch.empty()) return false;
        const double start = batch.front().time;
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
        auto overlaps = [&](double time) {
            auto it = std::lower_bound(batch.begin(), batch.end(), time - 1e-8,
                [](const Keyframe& key, double t) { return key.time < t; });
            return it != batch.end() && it->time <= time + 1e-8;
        };
        std::vector<Keyframe> merged;
        std::vector<uint8_t> mask;
        const double gap = keys.back().time + 1.0 / std::max(p.output.fps, 1.0);
        size_t next = 0;
        auto emit = [&] {
            merged.push_back(batch[next++]);
            mask.push_back(1);
        };
        for (auto old : p.keys) {
            if (action == Action::Insert && old.time >= at - 1e-8) old.time += gap;
            else if (overlaps(old.time)) {
                if (action == Action::Ask) return Result::Conflict;
                continue;
            }
            while (next < batch.size() && batch[next].time < old.time) emit();
            merged.push_back(std::move(old));
            mask.push_back(0);
        }
        while (next < batch.size()) emit();
        merged.front().own_lens = true;
        p.keys = std::move(merged);
        selected = std::move(mask);
        return Result::Applied;
    }
};

}  // namespace gui::render
