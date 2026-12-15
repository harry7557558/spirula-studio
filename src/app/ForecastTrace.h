#pragma once

// ForecastTrace -- everything TrainForecast is fed, as text: the setup, then a
// memory and a time line per step. SS_FORECAST_DUMP=<file> records a run and
// train_forecast_replay runs the models over it again, so a change to them is
// checked against real runs without training them (docs/notes/train-forecast.md).

#include "app/TrainForecast.h"

#include <algorithm>
#include <cinttypes>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace spirula {

inline void forecast_trace_setup(std::FILE* f, const ForecastSetup& s) {
    const DensifyConfig& d = s.schedule.densify();
    // The field after growth_factor is unused; the next is the step parts per GPU row.
    std::fprintf(f, "setup %d %" PRId64 " %d %d %d %d %d %d %d %d %d %.9g %" PRIu64 " %d",
                 s.schedule.total_steps(), s.schedule.cap(), s.start_step, s.steps_per_save,
                 s.distinct_batches, s.sh_degree, s.sh_degree_every, d.refine_every,
                 d.refine_start_iter, d.refine_stop_iter, d.refine_stop_num_iter,
                 (double)d.growth_factor, (uint64_t)0, kStepParts);
    std::fprintf(f, " %zu", d.growth_caps.size());
    for (const auto& [first, n] : d.growth_caps) std::fprintf(f, " %d %" PRId64, first, (int64_t)n);
    std::fprintf(f, " %zu", s.resolution_stages.size());
    for (const auto& [first, div] : s.resolution_stages) std::fprintf(f, " %d %d", first, div);
    std::fprintf(f, "\nreg %d %d\n", s.reg_start_step, s.validation_every);
}

inline void forecast_trace_sample(std::FILE* f, const MemorySample& m) {
    std::fprintf(f, "m %d %" PRId64 " %" PRId64, m.step, m.splats_ran, m.splats_next);
    for (size_t v : m.pool_used) std::fprintf(f, " %zu", v);
    for (size_t v : m.pool_cap) std::fprintf(f, " %zu", v);
    std::fprintf(f, " %zu %d %d %d %" PRIu64 " %" PRIu64 " %" PRIu64 " %" PRIu64 " %zu %zu",
                 m.scratch, (int)m.has_process, (int)m.has_used, (int)m.has_total,
                 m.process_bytes, m.used_bytes, m.total_bytes, m.process_peak_bytes, m.sh_bytes,
                 m.arena_cap);
    for (size_t v : m.phase_pixels) std::fprintf(f, " %zu", v);
    for (size_t v : m.phase_splats) std::fprintf(f, " %zu", v);
    std::fprintf(f, " %" PRId64 " %" PRId64 " %" PRId64, m.isect_pairs, m.isect_count,
                 m.isect_step);
    for (size_t v : m.phase_capped) std::fprintf(f, " %zu", v);
    std::fprintf(f, " %" PRId64 " %d", m.isect_finer, m.resolution_divisor);
    for (const auto* a : {&m.pool_train, &m.pool_train_cap})
        for (size_t v : *a) std::fprintf(f, " %zu", v);
    for (const auto* a : {&m.train_pixels, &m.train_splats, &m.train_capped})
        for (size_t v : *a) std::fprintf(f, " %zu", v);
    std::fprintf(f, "\n");
}

// A step as the time model saw it: add_step's arguments (wall < 0: left out),
// add_regularizer's (kind 1 a probe, 2 a pass, 0 none) and the breakdown's sample.
struct ForecastTraceStep {
    double wall = 0.0, gpu = -1.0, reg = 0.0;
    int64_t splats = 0, reg_splats = 0;
    int reg_kind = 0;
    StepSample sample;
};

inline void forecast_trace_step(std::FILE* f, const ForecastTraceStep& t) {
    const StepSample& s = t.sample;
    std::fprintf(f, "t %d %.9g %.9g %" PRId64 " %.9g %d %.9g %.9g %.9g %d %d", s.step, t.wall,
                 t.gpu, t.splats, t.reg, t.reg_kind, s.wall_s, s.save_s, s.data_wait_s,
                 (int)s.densify, (int)s.timed);
    if (s.timed)
        for (const auto& row : s.gpu.s)
            for (double v : row) std::fprintf(f, " %.6g", v);
    std::fprintf(f, " %" PRId64 " %d %.9g\n", t.reg_splats, s.resolution_divisor, s.val_s);
}

struct ForecastTrace {
    ForecastSetup setup;
    // Step parts per GPU row; traces from before Validation existed say 0.
    int step_parts = (int)StepPart::Validation;
    std::vector<MemorySample> samples;
    std::vector<ForecastTraceStep> steps;
};

// A line's numbers in order; a field the line ends before reads as 0.
struct ForecastTraceLine {
    const char* at;
    uint64_t next() {
        char* end = nullptr;
        const uint64_t v = std::strtoull(at, &end, 10);
        if (end == at) return 0;
        at = end;
        return v;
    }
    double real() {
        char* end = nullptr;
        const double v = std::strtod(at, &end);
        if (end != at) at = end;
        return v;
    }
};

inline bool forecast_trace_read(const std::string& path, ForecastTrace& out) {
    std::FILE* f = std::fopen(path.c_str(), "r");
    if (!f) return false;
    out = ForecastTrace{};
    bool have_setup = false;
    std::vector<char> buf(1 << 16);
    while (std::fgets(buf.data(), (int)buf.size(), f)) {
        if (!std::strncmp(buf.data(), "setup ", 6)) {
            ForecastTraceLine l{buf.data() + 6};
            ForecastSetup& s = out.setup;
            DensifyConfig d;
            const int total = (int)l.next();
            const int64_t cap = (int64_t)l.next();
            s.start_step = (int)l.next();
            s.steps_per_save = (int)std::strtol(l.at, const_cast<char**>(&l.at), 10);
            s.distinct_batches = (int)l.next();
            s.sh_degree = (int)l.next();
            s.sh_degree_every = (int)l.next();
            d.refine_every = (int)l.next();
            d.refine_start_iter = (int)l.next();
            d.refine_stop_iter = (int)l.next();
            d.refine_stop_num_iter = (int)std::strtol(l.at, const_cast<char**>(&l.at), 10);
            d.growth_factor = (float)l.real();
            l.next();
            if (const int parts = (int)l.next(); parts > 0)
                out.step_parts = std::min(parts, kStepParts);
            for (size_t n = (size_t)l.next(); n > 0; --n) {
                const int first = (int)l.next();
                d.growth_caps.push_back({first, (int64_t)l.next()});
            }
            for (size_t n = (size_t)l.next(); n > 0; --n) {
                const int first = (int)l.next();
                s.resolution_stages.push_back({first, (int)l.next()});
            }
            s.schedule = SplatSchedule(d, total, cap);
            have_setup = true;
        } else if (!std::strncmp(buf.data(), "m ", 2)) {
            ForecastTraceLine l{buf.data() + 2};
            MemorySample m;
            m.step = (int)l.next();
            m.splats_ran = (int64_t)l.next();
            m.splats_next = (int64_t)l.next();
            for (size_t& v : m.pool_used) v = (size_t)l.next();
            for (size_t& v : m.pool_cap) v = (size_t)l.next();
            m.scratch = (size_t)l.next();
            m.has_process = l.next() != 0;
            m.has_used = l.next() != 0;
            m.has_total = l.next() != 0;
            m.process_bytes = l.next();
            m.used_bytes = l.next();
            m.total_bytes = l.next();
            m.process_peak_bytes = l.next();
            m.sh_bytes = (size_t)l.next();
            m.arena_cap = (size_t)l.next();
            for (size_t& v : m.phase_pixels) v = (size_t)l.next();
            for (size_t& v : m.phase_splats) v = (size_t)l.next();
            m.isect_pairs = (int64_t)l.next();
            m.isect_count = (int64_t)l.next();
            m.isect_step = (int64_t)l.next();
            for (size_t& v : m.phase_capped) v = (size_t)l.next();
            m.isect_finer = (int64_t)l.next();
            m.resolution_divisor = (int)l.next();
            for (auto* a : {&m.pool_train, &m.pool_train_cap})
                for (size_t& v : *a) v = (size_t)l.next();
            for (auto* a : {&m.train_pixels, &m.train_splats, &m.train_capped})
                for (size_t& v : *a) v = (size_t)l.next();
            out.samples.push_back(m);
        } else if (!std::strncmp(buf.data(), "reg ", 4)) {
            char* end = nullptr;
            out.setup.reg_start_step = (int)std::strtol(buf.data() + 4, &end, 10);
            out.setup.validation_every = (int)std::strtol(end, nullptr, 10);
        } else if (!std::strncmp(buf.data(), "t ", 2)) {
            ForecastTraceLine l{buf.data() + 2};
            ForecastTraceStep t;
            StepSample& ss = t.sample;
            ss.step = (int)l.real();
            t.wall = l.real();
            t.gpu = l.real();
            t.splats = (int64_t)l.real();
            t.reg = l.real();
            t.reg_kind = (int)l.real();
            ss.wall_s = l.real();
            ss.save_s = l.real();
            ss.data_wait_s = l.real();
            ss.densify = l.real() != 0.0;
            ss.timed = l.real() != 0.0;
            if (ss.timed)
                for (int p = 0; p < out.step_parts; ++p)
                    for (double& v : ss.gpu.s[p]) v = l.real();
            t.reg_splats = (int64_t)l.real();
            ss.resolution_divisor = (int)l.next();
            ss.val_s = l.real();
            if (t.reg_splats <= 0) t.reg_splats = t.splats;
            out.steps.push_back(t);
        }
    }
    std::fclose(f);
    return have_setup && !out.samples.empty();
}

}  // namespace spirula
