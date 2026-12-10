// SplatQuantize.cpp -- see SplatQuantize.h.

#include "checkpoint/SplatQuantize.h"

#include "core/HardwareThreads.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <random>
#include <stdexcept>

namespace spirula::codec {
namespace {

// Histogram of up to 1024 bins blended between uniform and quantile spacing,
// then the k bin ranges of least weighted squared error by dynamic programming.
std::vector<float> quantize_finite(const std::vector<float>& sorted, int k, double alpha, double gamma) {
    const int64_t n = int64_t(sorted.size());
    const double lo = sorted.front(), hi = sorted.back(), range = hi - lo;
    const int H = int(std::min<int64_t>(1024, n));
    const double iqr = double(sorted[size_t(std::floor(double(n) * 0.75))]) - sorted[size_t(std::floor(double(n) * 0.25))];
    const double beta = std::max(0.5, std::min(0.999, 1 - iqr / range));
    std::vector<double> counts((size_t)H), sums((size_t)H);
    for (int64_t i = 0; i < n; ++i) {
        const double uniform = (sorted[size_t(i)] - lo) / range, quantile = double(i) / double(n);
        const int bin = std::min(H - 1, int(std::floor(H * (beta * quantile + (1 - beta) * uniform))));
        counts[size_t(bin)] += 1;
        sums[size_t(bin)] += sorted[size_t(i)];
    }
    std::vector<double> centers((size_t)H), pw(size_t(H) + 1), pwx(size_t(H) + 1), pwxx(size_t(H) + 1);
    int non_empty = 0;
    for (int i = 0; i < H; ++i) {
        const size_t b = size_t(i);
        centers[b] = counts[b] > 0 ? sums[b] / counts[b] : lo + (i + 0.5) / H * range;
        const double w = counts[b] > 0 ? std::pow(counts[b], alpha) * std::exp(gamma * (centers[b] - hi)) : 0;
        non_empty += counts[b] > 0;
        pw[b + 1] = pw[b] + w;
        pwx[b + 1] = pwx[b] + w * centers[b];
        pwxx[b + 1] = pwxx[b] + w * centers[b] * centers[b];
    }
    auto cost = [&](int a, int b) {
        const double w = pw[size_t(b) + 1] - pw[size_t(a)];
        if (w <= 0) return 0.0;
        const double wx = pwx[size_t(b) + 1] - pwx[size_t(a)];
        return pwxx[size_t(b) + 1] - pwxx[size_t(a)] - wx * wx / w;
    };
    auto mean = [&](int a, int b) {
        const double w = pw[size_t(b) + 1] - pw[size_t(a)];
        if (w <= 0) return (centers[size_t(a)] + centers[size_t(b)]) * 0.5;
        return (pwx[size_t(b) + 1] - pwx[size_t(a)]) / w;
    };
    const int K = std::min(k, non_empty);
    constexpr double kInf = 1e30;
    std::vector<double> prev((size_t)H), next((size_t)H);
    std::vector<std::vector<int>> split(size_t(K) + 1);
    for (int j = 0; j < H; ++j) prev[size_t(j)] = cost(0, j);
    for (int m = 2; m <= K; ++m) {
        std::vector<int>& at = split[size_t(m)];
        at.assign(size_t(H), 0);
#pragma omp parallel for schedule(dynamic, 16) num_threads(spirula::omp_threads())
        for (int j = m - 1; j < H; ++j) {
            double best = kInf;
            int best_s = m - 2;
            for (int s = m - 2; s < j; ++s) {
                const double c = prev[size_t(s)] + cost(s + 1, j);
                if (c < best) { best = c; best_s = s; }
            }
            next[size_t(j)] = best;
            at[size_t(j)] = best_s;
        }
        std::fill(next.begin(), next.begin() + (m - 1), kInf);
        prev.swap(next);
    }
    std::vector<float> out((size_t)K);
    for (int m = K, j = H - 1; m >= 1; --m) {
        const int s = m > 1 ? split[size_t(m)][size_t(j)] : -1;
        out[size_t(m) - 1] = float(mean(s + 1, j));
        j = s;
    }
    std::sort(out.begin(), out.end());
    return out;
}

// Eight independent sums, which compilers vectorize without reassociating.
float squared(const float* a, const float* b, int dims) {
    float lane[8] = {};
    int k = 0;
    for (; k + 8 <= dims; k += 8)
        for (int j = 0; j < 8; ++j) {
            const float v = a[k + j] - b[k + j];
            lane[j] += v * v;
        }
    float d = ((lane[0] + lane[4]) + (lane[1] + lane[5])) + ((lane[2] + lane[6]) + (lane[3] + lane[7]));
    for (; k < dims; ++k) d += (a[k] - b[k]) * (a[k] - b[k]);
    return d;
}

int nearest(const float* p, const float* centroids, int count, int dims, double* distance = nullptr) {
    float best = std::numeric_limits<float>::infinity();
    int at = 0;
    for (int c = 0; c < count; ++c) {
        const float d = squared(p, centroids + size_t(c) * size_t(dims), dims);
        if (d < best) { best = d; at = c; }
    }
    if (distance) *distance = best;
    return at;
}

// Weighted k-means++ seeding then Lloyd over `members` (indices into points).
void lloyd(const float* points, const float* weights, const std::vector<int64_t>& members, int dims, int count,
           int iterations, uint32_t seed, float* centroids, std::vector<int>& labels,
           std::vector<double>* distances = nullptr) {
    const size_t n = members.size(), D = size_t(dims);
    std::mt19937_64 rng(seed);
    std::uniform_real_distribution<double> uniform(0.0, 1.0);
    // The group's rows side by side: seeding sweeps all of them once per entry.
    std::vector<float> local(n * D), local_w(n);
    for (size_t i = 0; i < n; ++i) {
        std::copy(points + size_t(members[i]) * D, points + size_t(members[i] + 1) * D, local.begin() + long(i * D));
        local_w[i] = weights[members[i]];
    }
    auto w = [&](size_t i) { return double(local_w[i]) + 1e-6; };
    auto point = [&](size_t i) { return local.data() + i * D; };
    std::vector<double> dist(n, std::numeric_limits<double>::infinity());
    // Inside the group loop this stays on one thread; a large group gets them all.
    [[maybe_unused]] const bool wide = double(n) * count >= double(1 << 22);
    {
        double total = 0;
        for (size_t i = 0; i < n; ++i) total += w(i);
        double pick = uniform(rng) * total;
        size_t first = 0;
        for (; first + 1 < n && (pick -= w(first)) > 0; ++first) {}
        std::copy(point(first), point(first) + D, centroids);
    }
    for (int c = 1; c < count; ++c) {
        const float* last = centroids + size_t(c - 1) * D;
#pragma omp parallel for schedule(static) if (wide) num_threads(spirula::omp_threads())
        for (int64_t i = 0; i < int64_t(n); ++i)
            dist[size_t(i)] = std::min(dist[size_t(i)], double(squared(point(size_t(i)), last, dims)));
        double total = 0;
        for (size_t i = 0; i < n; ++i) total += w(i) * dist[i];
        size_t chosen = size_t(uniform(rng) * double(n)) % n;
        if (total > 0) {
            double pick = uniform(rng) * total;
            for (size_t i = 0; i < n; ++i)
                if ((pick -= w(i) * dist[i]) <= 0 && dist[i] > 0) { chosen = i; break; }
        }
        std::copy(point(chosen), point(chosen) + D, centroids + size_t(c) * D);
    }

    labels.assign(n, 0);
    std::vector<double> sums(size_t(count) * D), plain(size_t(count) * D), weight((size_t)count);
    std::vector<int64_t> sizes((size_t)count);
    for (int it = 0; it <= iterations; ++it) {
#pragma omp parallel for schedule(static) if (wide) num_threads(spirula::omp_threads())
        for (int64_t i = 0; i < int64_t(n); ++i)
            labels[size_t(i)] = nearest(point(size_t(i)), centroids, count, dims, &dist[size_t(i)]);
        if (it == iterations) {
            if (distances) *distances = std::move(dist);
            break;
        }
        std::fill(sums.begin(), sums.end(), 0.0);
        std::fill(plain.begin(), plain.end(), 0.0);
        std::fill(weight.begin(), weight.end(), 0.0);
        std::fill(sizes.begin(), sizes.end(), 0);
        for (size_t i = 0; i < n; ++i) {
            const size_t c = size_t(labels[i]);
            const double wi = local_w[i];
            weight[c] += wi;
            ++sizes[c];
            for (size_t k = 0; k < D; ++k) {
                sums[c * D + k] += wi * point(i)[k];
                plain[c * D + k] += point(i)[k];
            }
        }
        for (int c = 0; c < count; ++c) {
            float* out = centroids + size_t(c) * D;
            if (sizes[size_t(c)] == 0) {
                // An empty entry takes the point its current entry fits worst.
                const size_t worst = size_t(std::max_element(dist.begin(), dist.end()) - dist.begin());
                std::copy(point(worst), point(worst) + D, out);
                dist[worst] = 0;
                continue;
            }
            const bool weighted = weight[size_t(c)] > 0;
            for (size_t k = 0; k < D; ++k)
                out[k] = float(weighted ? sums[size_t(c) * D + k] / weight[size_t(c)]
                                        : plain[size_t(c) * D + k] / double(sizes[size_t(c)]));
        }
    }
}

}  // namespace

Codebook quantize_1d(const std::vector<const float*>& columns, int64_t rows, float alpha, float gamma) {
    constexpr int k = 256;
    Codebook out;
    out.centroids.assign(k, 0.0f);
    out.labels.assign(size_t(rows) * columns.size(), 0);
    std::vector<float> finite;
    finite.reserve(out.labels.size());
    bool neg_inf = false, pos_inf = false;
    for (const float* column : columns)
        for (int64_t i = 0; i < rows; ++i) {
            const float v = column[i];
            if (std::isfinite(v)) finite.push_back(v);
            else if (v == -std::numeric_limits<float>::infinity()) neg_inf = true;
            else if (v == std::numeric_limits<float>::infinity()) pos_inf = true;
        }
    if (out.labels.empty()) return out;
    std::sort(finite.begin(), finite.end());
    const int lo_slots = neg_inf, hi_slots = pos_inf;
    const float first = finite.empty() ? 0.0f : finite.front(), last = finite.empty() ? 0.0f : finite.back();
    if (!lo_slots && !hi_slots && double(last) - first < 1e-20) {
        std::fill(out.centroids.begin(), out.centroids.end(), first);
        return out;
    }
    const int k_finite = std::max(0, k - lo_slots - hi_slots);
    std::vector<float> values;
    if (finite.empty() || !k_finite) {}
    else if (double(last) - first < 1e-20) values = {first};
    else values = quantize_finite(finite, k_finite, alpha, gamma);
    const float neg_value = first - 20, pos_value = last + 20;
    std::copy(values.begin(), values.end(), out.centroids.begin() + lo_slots);
    const float pad = !values.empty() ? values.back() : neg_inf ? neg_value : pos_value;
    std::fill(out.centroids.begin() + lo_slots + long(values.size()), out.centroids.end() - hi_slots, pad);
    if (lo_slots) out.centroids.front() = neg_value;
    if (hi_slots) out.centroids.back() = pos_value;

    std::vector<double> mid(k - 1);
    for (int i = 0; i + 1 < k; ++i) mid[size_t(i)] = (double(out.centroids[size_t(i)]) + out.centroids[size_t(i) + 1]) * 0.5;
    size_t at = 0;
    for (const float* column : columns)
        for (int64_t i = 0; i < rows; ++i) {
            // NaN compares false everywhere and lands on the last entry, as in splat-transform.
            const double v = column[i];
            int a = 0, b = k - 1;
            while (a < b) {
                const int m = (a + b) >> 1;
                if (v < mid[size_t(m)]) b = m;
                else a = m + 1;
            }
            out.labels[at++] = uint8_t(a);
        }
    return out;
}

Palette kmeans_palette(const float* points, int64_t rows, int dims, const float* weights, int64_t size,
                       int iterations, const std::function<bool()>& cancelled) {
    Palette out;
    const size_t D = size_t(dims);
    if (rows <= size) {
        out.count = rows;
        out.centroids.assign(points, points + size_t(rows) * D);
        out.labels.resize(size_t(rows));
        std::iota(out.labels.begin(), out.labels.end(), 0u);
        return out;
    }
    auto stop = [&] { return cancelled && cancelled(); };

    // Coarse level: about sqrt(size) entries, fit to a sample.
    const int coarse = int(std::clamp<int64_t>(int64_t(std::lround(std::sqrt(double(size)))), 1, size));
    std::vector<int64_t> sample(size_t(std::min<int64_t>(rows, int64_t(coarse) * 128)));
    {
        std::mt19937_64 rng(12345);
        const int64_t step = rows / int64_t(sample.size());
        for (size_t i = 0; i < sample.size(); ++i)
            sample[i] = int64_t(i) * step + int64_t(rng() % uint64_t(std::max<int64_t>(step, 1)));
    }
    std::vector<float> coarse_centroids(size_t(coarse) * D);
    std::vector<int> scratch;
    lloyd(points, weights, sample, dims, coarse, iterations, 1, coarse_centroids.data(), scratch);
    if (stop()) return out;

    std::vector<int> group((size_t)rows);
    std::vector<double> group_dist((size_t)rows);
#pragma omp parallel for schedule(static) num_threads(spirula::omp_threads())
    for (int64_t i = 0; i < rows; ++i)
        group[size_t(i)] = nearest(points + size_t(i) * D, coarse_centroids.data(), coarse, dims, &group_dist[size_t(i)]);
    if (stop()) return out;
    std::vector<std::vector<int64_t>> members((size_t)coarse);
    for (int64_t i = 0; i < rows; ++i) members[size_t(group[size_t(i)])].push_back(i);
    // A group far above the average is split again, so that none holds up the rest.
    const size_t limit = std::max<size_t>(8192, size_t(4 * rows / coarse));
    for (size_t g = 0; g < size_t(coarse); ++g) {
        if (members[g].size() <= limit) continue;
        const int parts = int((members[g].size() + limit / 2 - 1) / (limit / 2));
        std::vector<float> sub(size_t(parts) * D);
        std::vector<int> labels;
        std::vector<double> distances;
        lloyd(points, weights, members[g], dims, parts, 3, uint32_t(500 + g), sub.data(), labels, &distances);
        std::vector<std::vector<int64_t>> split((size_t)parts);
        for (size_t i = 0; i < labels.size(); ++i) {
            split[size_t(labels[i])].push_back(members[g][i]);
            group_dist[size_t(members[g][i])] = distances[i];
        }
        members[g] = std::move(split[0]);
        for (int k = 1; k < parts; ++k) members.push_back(std::move(split[size_t(k)]));
    }
    if (stop()) return out;
    const int groups = int(members.size());
    std::vector<double> error((size_t)groups);
    for (size_t g = 0; g < size_t(groups); ++g)
        for (int64_t i : members[g]) error[g] += (double(weights[i]) + 1e-6) * group_dist[size_t(i)];

    // Entries per group in proportion to its error, at least one, at most its points.
    const double total = std::accumulate(error.begin(), error.end(), 0.0);
    std::vector<int64_t> entries(size_t(groups), 0);
    std::vector<double> share((size_t)groups);
    int64_t given = 0;
    for (size_t g = 0; g < size_t(groups); ++g) {
        const int64_t cap = int64_t(members[g].size());
        share[g] = total > 0 ? double(size) * error[g] / total : double(size) * double(cap) / double(rows);
        entries[g] = cap ? std::clamp<int64_t>(int64_t(share[g]), 1, cap) : 0;
        given += entries[g];
    }
    while (given != size) {
        // Hand out (or take back) one entry where the share is furthest from the count.
        size_t best = size_t(groups);
        double best_gap = 0;
        for (size_t g = 0; g < size_t(groups); ++g) {
            const int64_t cap = int64_t(members[g].size());
            const double gap = share[g] - double(entries[g]);
            if (given < size ? (entries[g] < cap && (best == size_t(groups) || gap > best_gap))
                             : (entries[g] > 1 && (best == size_t(groups) || gap < best_gap))) {
                best = g;
                best_gap = gap;
            }
        }
        if (best == size_t(groups)) break;
        entries[best] += given < size ? 1 : -1;
        given += given < size ? 1 : -1;
    }

    std::vector<int64_t> first(size_t(groups) + 1, 0);
    for (size_t g = 0; g < size_t(groups); ++g) first[g + 1] = first[g] + entries[g];
    out.count = first.back();
    out.centroids.assign(size_t(out.count) * D, 0.0f);
    out.labels.assign(size_t(rows), 0);
    auto fit = [&](int g) {
        const auto& m = members[size_t(g)];
        if (m.empty() || (cancelled && cancelled())) return;
        std::vector<int> labels;
        lloyd(points, weights, m, dims, int(entries[size_t(g)]), iterations, uint32_t(1000 + g),
              out.centroids.data() + size_t(first[size_t(g)]) * D, labels);
        for (size_t i = 0; i < m.size(); ++i) out.labels[size_t(m[i])] = uint32_t(first[size_t(g)] + labels[i]);
    };
    // Largest first: those one at a time over every thread, then a group per thread.
    std::vector<int> by_cost((size_t)groups);
    std::iota(by_cost.begin(), by_cost.end(), 0);
    auto cost = [&](int g) { return double(members[size_t(g)].size()) * double(entries[size_t(g)]); };
    std::sort(by_cost.begin(), by_cost.end(), [&](int a, int b) { return cost(a) > cost(b) || (cost(a) == cost(b) && a < b); });
    int wide = 0;
    while (wide < groups && cost(by_cost[size_t(wide)]) >= double(1 << 22)) fit(by_cost[size_t(wide++)]);
#pragma omp parallel for schedule(dynamic, 1) num_threads(spirula::omp_threads())
    for (int k = wide; k < groups; ++k) fit(by_cost[size_t(k)]);
    return out;
}

std::vector<float> sh_palette_weights(const float* opacity, const float* log_scales, int64_t rows) {
    std::vector<float> area((size_t)rows), weights((size_t)rows);
    for (int64_t i = 0; i < rows; ++i) {
        const float* s = log_scales + size_t(i) * 3;
        area[size_t(i)] = std::max(s[0], s[1]) + std::max(std::min(s[0], s[1]), s[2]);
    }
    std::vector<float> sorted(area);
    for (float& v : sorted) if (std::isnan(v)) v = std::numeric_limits<float>::infinity();
    std::nth_element(sorted.begin(), sorted.begin() + rows / 2, sorted.end());
    const float median = rows ? sorted[size_t(rows / 2)] : 0.0f;
    double total = 0;
    for (int64_t i = 0; i < rows; ++i) {
        const float a = std::clamp(opacity[i], 0.0f, 1.0f);
        float w = a * std::exp(0.25f * (area[size_t(i)] - median));
        if (!std::isfinite(w)) w = 0;
        weights[size_t(i)] = w;
        total += w;
    }
    if (!(total > 0)) std::fill(weights.begin(), weights.end(), 1.0f);
    else for (float& w : weights) w = float(w * double(rows) / total);
    return weights;
}

double sh_color_error(const float* points, const float* decoded, int64_t rows, int dims, const float* weights) {
    double sum = 0, total = 0;
    for (int64_t i = 0; i < rows; ++i) {
        double d = 0;
        for (int k = 0; k < dims; ++k) {
            const double v = double(points[size_t(i) * size_t(dims) + size_t(k)]) - decoded[size_t(i) * size_t(dims) + size_t(k)];
            d += v * v;
        }
        sum += weights[i] * d;
        total += weights[i];
    }
    constexpr double kPi = 3.14159265358979323846;
    return total > 0 ? 255 * std::sqrt(sum / total / 3 / (4 * kPi)) : 0;
}

}  // namespace spirula::codec
