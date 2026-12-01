#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <stdexcept>
#include <vector>

#include "sfm/ba/Problem.h"
#include "sfm/core/Model.h"

namespace sfm {

class PerImageLensPrior {
    using Gram = std::array<double, 55>;
    struct Parent {
        uint32_t sample_id;
        Gram gram;
    };

public:
    PerImageLensPrior(double observations, const std::map<uint32_t, Camera>& defaults)
        : observations_(observations), defaults_(defaults) {}

    void record(uint32_t shared_id, const Camera& split) {
        if (observations_ == 0 || !split.isFisheye()) return;
        auto [it, inserted] = parents_.try_emplace(shared_id);
        if (inserted) {
            const Camera& c = defaults_.at(split.id);
            it->second = {split.id, c.model == CamModel::ThinPrismFisheye
                                      ? circleGram<true>(c) : circleGram<false>(c)};
        }
        by_camera_.emplace(split.id, &it->second);
    }

    bool empty() const { return by_camera_.empty(); }

    void profile(const char* stage) const {
        for (const auto& [id, parent] : parents_) {
            const Camera& c = defaults_.at(parent.sample_id);
            slog::diag(slog::Tag::Map,
                       "[prof] lens prior %s shared %u w %.8g intr %.17g %.17g %.17g %.17g "
                       "%.17g %.17g %.17g %.17g %.17g %.17g %.17g %.17g",
                       stage, id, observations_, c.fx, c.fy, c.cx, c.cy, c.k1, c.k2,
                       c.p1, c.p2, c.k3, c.k4, c.sx1, c.sy1);
        }
    }

    void addTo(BAProblem& problem, const std::vector<Image*>& images) const {
        struct Work {
            const Camera* camera = nullptr;
            const Gram* circle;
            BAProblem::IntrinsicsPrior* prior;
        };
        std::vector<Work> work(images.size());
        problem.intrinsics_priors.reserve(by_camera_.size());
        for (uint32_t i = 0; i < problem.num_images; ++i) {
            const auto it = by_camera_.find(images[i]->camera_id);
            if (it == by_camera_.end()) continue;
            const Camera& c = defaults_.at(it->first);
            const uint32_t g = problem.image_group[i];
            const uint32_t n = c.model == CamModel::ThinPrismFisheye ? 10 : 6;
            if (problem.groups[g].n_intr < n) continue;
            auto& prior = problem.intrinsics_priors.emplace_back();
            prior.group = g;
            prior.count = n;
            packIntrinsics(c, prior.reference.data());
            work[i] = {&c, &it->second->gram, &prior};
        }
        if (problem.intrinsics_priors.empty()) return;
        for (uint32_t o = 0; o < problem.num_obs; ++o) {
            const uint32_t i = problem.obs_image[o];
            const Work& w = work[i];
            if (!w.camera) continue;
            const double* X = &problem.points[3 * (size_t)problem.obs_point[o]];
            const Pose& pose = images[i]->pose;
            const Vec3 p = mul(pose.R, Vec3{X[0], X[1], X[2]}) + pose.t;
            const double r = std::hypot(p.x, p.y);
            const double s = r ? std::atan2(r, p.z) / r : 0;
            if (w.prior->count == 10) addGram<true>(*w.camera, s * p.x, s * p.y, w.prior->precision);
            else addGram<false>(*w.camera, s * p.x, s * p.y, w.prior->precision);
        }
        for (const Work& w : work)
            if (w.camera) precision(*w.circle, *w.prior);
    }

private:
    static size_t lower(size_t row, size_t col) { return row * (row + 1) / 2 + col; }

    template <bool Thin, size_t N>
    static void addGram(const Camera& c, double x, double y, std::array<double, N>& gram) {
        const double r2 = x*x + y*y;
        const double radial = 1 + r2 * (c.k1 + r2 * (c.k2 + r2 * (c.k3 + r2 * c.k4)));
        const double xr = x * r2, yr = y * r2;
        const double r4 = r2 * r2;
        constexpr size_t n = Thin ? 10 : 6;
        double u[n] = {x * radial, 0, c.fx * xr, c.fx * xr * r2};
        double v[n] = {0, y * radial, c.fy * yr, c.fy * yr * r2};
        constexpr size_t k3 = Thin ? 6 : 4;
        u[k3] = c.fx * xr * r4;
        v[k3] = c.fy * yr * r4;
        u[k3 + 1] = u[k3] * r2;
        v[k3 + 1] = v[k3] * r2;
        if constexpr (Thin) {
            const double xy2 = 2*x*y, xx = r2 + 2*x*x, yy = r2 + 2*y*y;
            u[0] += c.p1 * xy2 + c.p2 * xx + c.sx1 * r2;
            v[1] += c.p1 * yy + c.p2 * xy2 + c.sy1 * r2;
            u[4] = c.fx * xy2; u[5] = c.fx * xx; u[8] = c.fx * r2;
            v[4] = c.fy * yy; v[5] = c.fy * xy2; v[9] = c.fy * r2;
        }
        for (size_t a = 0; a < n; ++a)
            for (size_t b = 0; b <= a; ++b) gram[lower(a, b)] += u[a]*u[b] + v[a]*v[b];
    }

    template <bool Thin>
    static Gram circleGram(const Camera& c) {
        constexpr int spokes = 64, rings = 32, samples = 128;
        constexpr double cap = M_PI;
        const double r = 0.5 * std::min(c.width, c.height);
        const Vec2 center{0.5 * c.width, 0.5 * c.height};
        Gram gram{};
        for (int j = 0; j < spokes; ++j) {
            const double az = 2 * M_PI * j / spokes;
            const double x = std::cos(az), y = std::sin(az);
            auto outside = [&](double theta) {
                const double s = std::sin(theta);
                const Vec2 p = c.project({s * x, s * y, std::cos(theta)});
                const double dx = p.x - center.x, dy = p.y - center.y;
                return !(dx*dx + dy*dy <= r*r);
            };
            double edge = cap;
            for (int i = 1; i <= samples; ++i) {
                double hi = cap * i / samples;
                if (!outside(hi)) continue;
                double lo = cap * (i - 1) / samples;
                for (int step = 0; step < 16; ++step) {
                    const double theta = 0.5 * (lo + hi);
                    (outside(theta) ? hi : lo) = theta;
                }
                edge = lo;
                break;
            }
            for (int i = 1; i <= rings; ++i) {
                const double theta = edge * i / rings;
                addGram<Thin>(c, theta * x, theta * y, gram);
            }
        }
        for (double& v : gram) v /= rings * spokes;
        return gram;
    }

    void precision(const Gram& C, BAProblem::IntrinsicsPrior& prior) const {
        // Whitened mode weights 1/(1 + eta/64) give H = w C (C + A/64)^-1 C.
        constexpr double support_scale = 64;
        const size_t n = prior.count;
        Gram L;
        for (size_t a = 0; a < n; ++a)
            for (size_t b = 0; b <= a; ++b) {
                const size_t ab = lower(a, b);
                double x = C[ab] + prior.precision[ab] / support_scale;
                for (size_t k = 0; k < b; ++k) x -= L[lower(a, k)] * L[lower(b, k)];
                if (a == b) {
                    if (!(x > 0)) throw std::runtime_error("singular fisheye prior metric");
                    L[ab] = std::sqrt(x);
                } else {
                    L[ab] = x / L[lower(b, b)];
                }
            }
        double Y[10][10];
        for (size_t a = 0; a < n; ++a)
            for (size_t b = 0; b < n; ++b) {
                double x = C[lower(std::max(a, b), std::min(a, b))];
                for (size_t k = 0; k < a; ++k) x -= L[lower(a, k)] * Y[k][b];
                Y[a][b] = x / L[lower(a, a)];
            }
        for (size_t a = 0; a < n; ++a)
            for (size_t b = 0; b <= a; ++b) {
                double x = 0;
                for (size_t k = 0; k < n; ++k) x += Y[k][a] * Y[k][b];
                prior.precision[lower(a, b)] = observations_ * x;
            }
    }

    double observations_;
    const std::map<uint32_t, Camera>& defaults_;
    std::map<uint32_t, Parent> parents_;
    std::map<uint32_t, const Parent*> by_camera_;
};

}  // namespace sfm
