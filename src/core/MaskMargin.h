#pragma once
// Component-sized binary mask margins shared by sam::Masker and the mask editor.
// Header-only and model-free, so the editor's test binary links no sam::.

#include "core/DistanceTransform.h"
#include "core/HostMemory.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <vector>

namespace margin {

// Signed Euclidean pixels for a box: the odd kernel SIZE first, the radius half
// of it, so the box changes by 2r = `ratio` of its mean side. Floor of 3 on the
// size keeps a tiny detection moving; ratio 0 is exactly 0.
inline int radius_px(float x0, float y0, float x1, float y1, float ratio) {
    if (ratio == 0.0f) return 0;
    const float bw = std::max(1.0f, x1 - x0);
    const float bh = std::max(1.0f, y1 - y0);
    int k = (int)(std::fabs(ratio) * 0.5f * (bw + bh));
    if (k < 3) k = 3;
    k |= 1;
    const int r = (k - 1) / 2;
    return ratio > 0.0f ? r : -r;
}

// ORs a w x h mask (>127 = set) into `hit` (1 = covered) with its boundary moved
// `radius` px: outward stops at the frame border, inward repeats the border
// pixel, so a subject the frame cuts off keeps that edge.
inline void accumulate(const uint8_t* m, int w, int h, int radius, std::vector<uint8_t>& hit) {
    const size_t n = (size_t)w * (size_t)h;
    if (w <= 0 || h <= 0 || hit.size() != n) return;
    if (radius == 0) {
        for (size_t i = 0; i < n; ++i)
            if (m[i] > 127) hit[i] = 1;
        return;
    }
    int x0 = w, y0 = h, x1 = -1, y1 = -1;
    for (int y = 0; y < h; ++y) {
        const uint8_t* row = m + (size_t)y * w;
        int rx0 = -1, rx1 = -1;
        for (int x = 0; x < w; ++x)
            if (row[x] > 127) { if (rx0 < 0) rx0 = x; rx1 = x; }
        if (rx0 < 0) continue;
        if (rx0 < x0) x0 = rx0;
        if (rx1 > x1) x1 = rx1;
        if (y < y0) y0 = y;
        y1 = y;
    }
    if (x1 < 0) return;
    // The bounding box plus the offset holds the whole answer.
    const int pad = radius < 0 ? -radius : radius;
    const int cx0 = radius > 0 ? std::max(0, x0 - pad) : x0 - pad;
    const int cy0 = radius > 0 ? std::max(0, y0 - pad) : y0 - pad;
    const int cx1 = radius > 0 ? std::min(w - 1, x1 + pad) : x1 + pad;
    const int cy1 = radius > 0 ? std::min(h - 1, y1 + pad) : y1 + pad;
    const int cw = cx1 - cx0 + 1, ch = cy1 - cy0 + 1;
    std::vector<uint8_t> crop((size_t)cw * ch);
    for (int y = 0; y < ch; ++y) {
        const uint8_t* src = m + (size_t)std::clamp(cy0 + y, 0, h - 1) * w;
        uint8_t* dst = crop.data() + (size_t)y * cw;
        for (int x = 0; x < cw; ++x)
            dst[x] = src[std::clamp(cx0 + x, 0, w - 1)] > 127 ? 1 : 0;
    }
    edt::apply_mask_boundary_offset_in_place(crop.data(), ch, cw, (float)radius);
    for (int y = 0; y < ch; ++y) {
        const int dy = cy0 + y;
        if (dy < 0 || dy >= h) continue;
        const uint8_t* src = crop.data() + (size_t)y * cw;
        uint8_t* dst = hit.data() + (size_t)dy * w;
        for (int x = 0; x < cw; ++x) {
            const int dx = cx0 + x;
            if (dx >= 0 && dx < w && src[x]) dst[dx] = 1;
        }
    }
}

// A component at least this covered by the kept pixels IS the kept object, under
// another phrase. SAM 3 "person" against "statue": 0.97+ on statues, 0.2 at most
// on people beside one.
constexpr double kKeptObjectShare = 0.8;

// Eight-connected pixels belong to one component, including diagonal edges.
// `keep` (w x h, nonzero = kept) drops a kept object's component before it grows:
// clearing the kept pixels afterwards would leave the margin as a ring round it.
inline void accumulate_components(const uint8_t* m, int w, int h, float ratio,
                                  std::vector<uint8_t>& hit, unsigned threads = 1,
                                  const uint8_t* keep = nullptr) {
    if (w <= 0 || h <= 0 || hit.size() != (size_t)w * h) return;
    if (ratio == 0.0f) {
        accumulate(m, w, h, 0, hit);
        return;
    }
    struct Run { int x0, x1, y; };
    struct Component {
        int x, y, w, h, radius;
        size_t first, end;
        size_t pixels() const { return (size_t)w * h; }
    };
    std::vector<uint8_t> pending(m, m + hit.size());
    std::vector<Run> runs, queued_runs;
    std::vector<Component> components;
    std::vector<uint8_t> crop;
    constexpr size_t bytes_per_pixel = sizeof(uint8_t) + sizeof(float);
    // Reserve extra space above one crop's serial scratch.
    size_t parallel_bytes = 0;
    if (threads > 1) {
        constexpr size_t max_parallel_bytes = 16u << 20;
        const size_t available = spirula::availableCommitBytes();
        parallel_bytes = available ? std::min(max_parallel_bytes, available / 16) : max_parallel_bytes;
    }
    const size_t queue_bytes = std::min(parallel_bytes / 4, hit.size() / 2);
    const size_t run_limit = (queue_bytes * 3 / 4) / sizeof(Run);
    const size_t component_limit = (queue_bytes / 4) / sizeof(Component);
    const size_t extra_scratch = parallel_bytes - queue_bytes;

    auto transform = [](const Component& c, const std::vector<Run>& source,
                        std::vector<uint8_t>& dst, unsigned edt_threads) {
        dst.assign(c.pixels(), 0);
        // Only this component gets its radius, even if other components share its crop.
        for (size_t i = c.first; i < c.end; ++i) {
            const Run& run = source[i];
            uint8_t* row = dst.data() + (size_t)(run.y - c.y) * c.w;
            std::fill(row + (run.x0 - c.x), row + (run.x1 - c.x + 1), 1);
        }
        // An out-of-frame replicated pixel cannot be closer than its in-frame twin.
        edt::apply_mask_boundary_offset_in_place(dst.data(), c.h, c.w,
                                                 (float)c.radius, edt_threads);
    };
    auto merge = [&](const Component& c, const std::vector<uint8_t>& src) {
        for (int y = 0; y < c.h; ++y) {
            uint8_t* dst = hit.data() + (size_t)(c.y + y) * w + c.x;
            const uint8_t* row = src.data() + (size_t)y * c.w;
            for (int x = 0; x < c.w; ++x)
                if (row[x]) dst[x] = 1;
        }
    };
    auto process_one = [&](const Component& c, const std::vector<Run>& source) {
        const auto workers = (unsigned)std::min<size_t>(
            threads, 1 + extra_scratch / edt::column_scratch_bytes(c.h, c.w));
        transform(c, source, crop, workers);
        merge(c, crop);
    };
    auto flush = [&] {
        if (components.empty()) return;
        size_t largest_crop = 0, largest_columns = 0, total_pixels = 0;
        for (const Component& c : components) {
            largest_crop = std::max(largest_crop, c.pixels());
            largest_columns = std::max(largest_columns, edt::column_scratch_bytes(c.h, c.w));
            total_pixels += c.pixels();
        }
        const size_t worker_scratch = largest_crop * bytes_per_pixel + largest_columns;
        const size_t workers = std::min({(size_t)threads, components.size(),
                                         1 + extra_scratch / worker_scratch,
                                         1 + (total_pixels - 1) / (32 * 1024)});
        if (workers == 1) {
            for (const Component& c : components) process_one(c, queued_runs);
        } else {
            // Threads the workers leave idle go to their transforms, a column scratch each.
            const size_t n = std::max<size_t>(workers, 1);
            const size_t spare = extra_scratch - std::min(extra_scratch, n * worker_scratch);
            const auto edt_threads = (unsigned)std::max<size_t>(
                1, std::min<size_t>(threads / n, 1 + spare / (n * largest_columns)));
            std::vector<uint8_t>{}.swap(crop);
            std::atomic<size_t> next{0};
            std::mutex merge_mutex;
            spirula::parallel_for((int64_t)workers, [&](int64_t, int64_t) {
                std::vector<uint8_t> worker_crop;
                worker_crop.reserve(largest_crop);
                for (;;) {
                    const size_t i = next.fetch_add(1, std::memory_order_relaxed);
                    if (i >= components.size()) break;
                    const Component& c = components[i];
                    transform(c, queued_runs, worker_crop, edt_threads);
                    std::lock_guard<std::mutex> lock(merge_mutex);
                    merge(c, worker_crop);
                }
            }, (unsigned)workers);
        }
        components.clear();
        queued_runs.clear();
    };
    auto take_run = [&](int x, int y) {
        uint8_t* row = pending.data() + (size_t)y * w;
        int left = x, right = x;
        while (left > 0 && row[left - 1] > 127) --left;
        while (right + 1 < w && row[right + 1] > 127) ++right;
        std::fill(row + left, row + right + 1, 0);
        runs.push_back({left, right, y});
        return right;
    };
    // The first pending pixel at or after x, or w: eight bytes a step, as most are not.
    auto next_pending = [&](int y, int x) {
        const uint8_t* row = pending.data() + (size_t)y * w;
        for (; x + 8 <= w; x += 8) {
            uint64_t v;
            std::memcpy(&v, row + x, sizeof v);
            if (v & 0x8080808080808080ull) break;
        }
        while (x < w && row[x] <= 127) ++x;
        return x;
    };
    for (int sy = 0; sy < h; ++sy)
    for (int sx = next_pending(sy, 0); sx < w; sx = next_pending(sy, sx + 1)) {
        runs.clear();
        sx = take_run(sx, sy);
        int x0 = runs.front().x0, x1 = runs.front().x1, y0 = sy, y1 = sy;
        for (size_t i = 0; i < runs.size(); ++i) {
            const Run run = runs[i];
            x0 = std::min(x0, run.x0); x1 = std::max(x1, run.x1);
            y0 = std::min(y0, run.y); y1 = std::max(y1, run.y);
            for (int y : {run.y - 1, run.y + 1}) {
                if (y < 0 || y >= h) continue;
                const uint8_t* row = pending.data() + (size_t)y * w;
                const int end = std::min(w - 1, run.x1 + 1);
                for (int x = std::max(0, run.x0 - 1); x <= end; ++x)
                    if (row[x] > 127) x = take_run(x, y);
            }
        }
        if (keep && ratio > 0.0f) {
            size_t total = 0, kept = 0;
            for (const Run& run : runs) {
                const uint8_t* row = keep + (size_t)run.y * w;
                total += (size_t)(run.x1 - run.x0 + 1);
                for (int x = run.x0; x <= run.x1; ++x) kept += row[x] != 0;
            }
            if ((double)kept >= kKeptObjectShare * (double)total) continue;
        }
        const int radius = radius_px((float)x0, (float)y0, (float)x1, (float)y1, ratio);
        if (radius == 1 || radius == -1) {
            // The inclusive inward threshold keeps pixels one step from background.
            for (const Run& run : runs) {
                const int pad = radius > 0 ? 1 : 0;
                uint8_t* row = hit.data() + (size_t)run.y * w;
                std::fill(row + std::max(0, run.x0 - pad),
                          row + std::min(w, run.x1 + pad + 1), 1);
                if (radius < 0) continue;
                for (int y : {run.y - 1, run.y + 1}) {
                    if (y < 0 || y >= h) continue;
                    row = hit.data() + (size_t)y * w;
                    std::fill(row + run.x0, row + run.x1 + 1, 1);
                }
            }
            continue;
        }
        const int pad = std::abs(radius);
        const int cx0 = std::max(0, x0 - pad), cy0 = std::max(0, y0 - pad);
        const int cx1 = std::min(w - 1, x1 + pad), cy1 = std::min(h - 1, y1 + pad);
        Component c{cx0, cy0, cx1 - cx0 + 1, cy1 - cy0 + 1, radius, 0, runs.size()};
        const size_t scratch = c.pixels() * bytes_per_pixel + edt::column_scratch_bytes(c.h, c.w);
        if (component_limit && runs.size() <= run_limit && scratch <= extra_scratch) {
            // Keep a large component's flood fill outside the bounded queue.
            if (components.size() == component_limit || runs.size() > run_limit - queued_runs.size())
                flush();
            if (components.capacity() == 0) {
                components.reserve(component_limit);
                queued_runs.reserve(run_limit);
            }
            c.first = queued_runs.size();
            queued_runs.insert(queued_runs.end(), runs.begin(), runs.end());
            c.end = queued_runs.size();
            components.push_back(c);
        } else {
            flush();
            process_one(c, runs);
        }
    }
    flush();
}

}  // namespace margin
