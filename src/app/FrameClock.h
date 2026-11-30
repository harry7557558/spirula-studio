#pragma once

// Which decoded frames are candidates and when a window is written: the one
// clock both decoders of app/FrameDecode.h walk. Also a plan's candidates as
// an ffmpeg `select` expression, so that decoder's child drops the rest
// itself instead of converting them and sending them over the pipe.

#include "app/FrameClip.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace app {

struct SelectClock {
    // A fixed rate is arithmetic on the index; `ends`, from the motion pass,
    // is the frame each window closes at. Both are walked forward only.
    int keep = 0, skip = 1;
    std::vector<int64_t> ends;
    size_t next = 0;
    FrameSpan span;

    bool candidate(int64_t i) {
        if (i < span.first || span.past(i)) return false;
        if (!ends.empty()) {
            while (next < ends.size() && ends[next] < i) ++next;
            return next < ends.size() && i > ends[next] - std::max(keep, 1) &&
                   i <= ends[next];
        }
        return keep == 0 ? (i % skip == 0) : (((i + keep) % skip) < keep);
    }
    bool step(int64_t i) {
        if (!ends.empty()) return next < ends.size() && i == ends[next];
        return keep == 0 || ((i + 1) % skip) == 0;
    }
};

// Consecutive candidate frames, both ends included.
struct FrameRun {
    int64_t first = 0, last = 0;
};

// A plan's candidates in the order a decoder meets them, asked of the clock
// itself so the two cannot disagree. Empty for a fixed rate.
inline std::vector<FrameRun> plan_runs(SelectClock clock) {
    std::vector<FrameRun> runs;
    if (clock.ends.empty()) return runs;
    clock.next = 0;
    const int64_t stop = *std::max_element(clock.ends.begin(), clock.ends.end());
    for (int64_t i = clock.span.first; i <= stop; i++) {
        if (!clock.candidate(i)) continue;
        if (!runs.empty() && runs.back().last + 1 == i) runs.back().last = i;
        else runs.push_back({i, i});
    }
    return runs;
}

inline void select_expr_append(const std::vector<FrameRun>& runs, size_t lo, size_t hi,
                               int64_t origin, std::string& out) {
    if (lo == hi) {
        out += "between(n," + std::to_string(runs[lo].first - origin) + "," +
               std::to_string(runs[lo].last - origin) + ")";
        return;
    }
    const size_t mid = lo + (hi - lo + 1) / 2;
    out += "if(lt(n," + std::to_string(runs[mid].first - origin) + "),";
    select_expr_append(runs, lo, mid - 1, origin, out);
    out += ",";
    select_expr_append(runs, mid, hi, origin, out);
    out += ")";
}

// Non-zero on exactly `runs`, where ffmpeg's `n` counts from frame `origin`.
// A halving tree, log2 of the runs deep: ffmpeg 6.1 and 9.0 refuse a flat sum
// of more than 100 terms, and functions nested about 100 deep.
inline std::string select_expr(const std::vector<FrameRun>& runs, int64_t origin) {
    std::string out;
    if (runs.empty()) return "0";
    select_expr_append(runs, 0, runs.size() - 1, origin, out);
    return out;
}

}  // namespace app
