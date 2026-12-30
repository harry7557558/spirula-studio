#include "sfm/lidar/DenseCloud.h"

#include <algorithm>
#include <cmath>
#include <numeric>

#include "sfm/ba/CpuParallel.h"

namespace sfm::lidar {

void DenseCloud::add(const float* xyz, const float* range, const float* intensity, uint32_t n,
                     uint32_t sweep) {
    if (n == 0) return;
    // Within the sweep first: nearest returns claim their neighbourhood.
    scratch_.build(xyz, 0, n);
    std::vector<uint32_t> order(n);
    std::iota(order.begin(), order.end(), 0u);
    std::sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) { return range[a] < range[b]; });
    struct Seed {
        uint32_t at;
        float sum[4];
        uint32_t count;
    };
    std::vector<Seed> seeds;
    std::vector<uint8_t> gone(n, 0);
    for (uint32_t i : order) {
        if (gone[i]) continue;
        Seed s{i, {0, 0, 0, 0}, 0};
        const float r = spacing_.at(range[i]);
        const float* c = xyz + 3 * (size_t)i;
        scratch_.within(c, r * r, [&](uint32_t j, float) {
            if (gone[j]) return;
            gone[j] = 1;
            const float* q = xyz + 3 * (size_t)j;
            s.sum[0] += q[0] - c[0];
            s.sum[1] += q[1] - c[1];
            s.sum[2] += q[2] - c[2];
            s.sum[3] += intensity[j];
            s.count++;
        });
        seeds.push_back(s);
    }
    // Then against what is kept: the nearest kept point within the seed's spacing.
    const int m = (int)seeds.size();
    std::vector<uint32_t> hit((size_t)m, UINT32_MAX);
    const int grain = 256;
    bacpu::Pool::get().run((m + grain - 1) / grain, [&](int task, int) {
        const int lo = task * grain, hi = std::min(m, lo + grain);
        for (int i = lo; i < hi; i++) {
            const float r = spacing_.at(range[seeds[(size_t)i].at]);
            Nearest best(1, r * r);
            forest_.nearest(xyz + 3 * (size_t)seeds[(size_t)i].at, best);
            if (best.count) hit[(size_t)i] = best.id[0];
        }
    });
    for (int i = 0; i < m; i++) {
        const Seed& s = seeds[(size_t)i];
        const float* c = xyz + 3 * (size_t)s.at;
        const float r = range[s.at];
        const uint32_t h = hit[(size_t)i];
        if (h == UINT32_MAX) {
            xyz_.insert(xyz_.end(), c, c + 3);
            sum_.insert(sum_.end(), s.sum, s.sum + 4);
            range_.push_back(r);
            count_.push_back(s.count);
            last_.push_back(sweep);
            sweeps_.push_back(1);
            continue;
        }
        if (last_[h] != sweep) {
            last_[h] = sweep;
            if (sweeps_[h] < UINT16_MAX) sweeps_[h]++;
        }
        // Seen from over twice as far, its footprint is the coarser one: left out.
        if (r > 2.0f * range_[h]) continue;
        const float* a = &xyz_[3 * (size_t)h];
        float* acc = &sum_[4 * (size_t)h];
        if (2.0f * r < range_[h]) {
            // ... and from under half as far it replaces what was there.
            acc[0] = acc[1] = acc[2] = acc[3] = 0;
            count_[h] = 0;
        }
        acc[0] += s.sum[0] + s.count * (c[0] - a[0]);
        acc[1] += s.sum[1] + s.count * (c[1] - a[1]);
        acc[2] += s.sum[2] + s.count * (c[2] - a[2]);
        acc[3] += s.sum[3];
        count_[h] += s.count;
        range_[h] = std::min(range_[h], r);
    }
    forest_.grow(xyz_.data(), (uint32_t)range_.size());
}

void DenseCloud::finish(int min_sweeps, std::vector<float>& xyz, std::vector<float>& intensity) const {
    xyz.clear();
    intensity.clear();
    for (size_t i = 0; i < range_.size(); i++) {
        if ((int)sweeps_[i] < min_sweeps || count_[i] == 0) continue;
        const float inv = 1.0f / (float)count_[i];
        for (int a = 0; a < 3; a++) xyz.push_back(xyz_[i * 3 + (size_t)a] + sum_[i * 4 + (size_t)a] * inv);
        intensity.push_back(sum_[i * 4 + 3] * inv);
    }
}

}  // namespace sfm::lidar
