#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <map>
#include <stdexcept>
#include <vector>

#include "i18n/catalog/Sfm.h"
#include "sfm/ba/CpuCamera.h"
#include "sfm/ba/Problem.h"
#include "sfm/core/Log.h"
#include "sfm/core/Model.h"
#include "sfm/core/Pose.h"

namespace sfm {

class PerImageLensPrior {
    using Gram = std::array<double, 55>;
    struct Parent {
        uint32_t sample_id;
        Gram gram;
        bool usable;
    };

public:
    static double weightFromOverride(const char* value) {
        if (value) {
            char* end = nullptr;
            const double w = std::strtod(value, &end);
            if (end != value && *end == '\0' && (!std::isfinite(w) || w >= 0)) return w;
        }
        return 10;
    }

    PerImageLensPrior(double observations, const std::map<uint32_t, Camera>& defaults)
        : observations_(observations), defaults_(defaults) {
        if (!std::isfinite(observations_) || observations_ > kMaxObservations) throwWeightError();
    }

    void record(uint32_t shared_id, const Camera& split) {
        if (observations_ == 0 || !split.isFisheye()) return;
        auto [it, inserted] = parents_.try_emplace(shared_id);
        if (inserted) {
            const Camera& c = defaults_.at(split.id);
            const Gram gram = c.model == CamModel::ThinPrismFisheye
                                  ? circleGram<true>(c) : circleGram<false>(c);
            const bool usable = gram[0] > 0 && gram[2] > 0 &&
                std::all_of(gram.begin(), gram.end(), [](double v) { return std::isfinite(v); });
            it->second = {split.id, gram, usable};
            if (!usable)
                slog::warn(slog::Tag::Map, spirula::i18n::msg::sfm::lens_prior_no_samples, {shared_id});
        }
        if (it->second.usable) by_camera_.emplace(split.id, &it->second);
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
            Pose world_to_camera;
        };
        std::vector<Work> work(images.size());
        problem.intrinsics_priors.reserve(by_camera_.size());
        for (uint32_t i = 0; i < problem.num_images; ++i) {
            const auto it = by_camera_.find(images[i]->camera_id);
            if (it == by_camera_.end()) continue;
            const Camera& c = defaults_.at(it->first);
            const uint32_t g = problem.image_group[i];
            const uint32_t n = std::min(problem.groups[g].n_intr,
                c.model == CamModel::ThinPrismFisheye ? 10u : 6u);
            if (n == 0) continue;
            auto& prior = problem.intrinsics_priors.emplace_back();
            prior.group = g;
            prior.count = n;
            packIntrinsics(c, prior.reference.data());
            Pose pose = unpackForSupport(&problem.poses[6 * (size_t)problem.image_frame[i]]);
            const uint32_t member = problem.image_member[i];
            if (member != kNoMember)
                pose = composePose(unpackForSupport(&problem.exts[problem.members[member].ext_offset]), pose);
            work[i] = {&c, &it->second->gram, &prior, pose};
        }
        if (problem.intrinsics_priors.empty()) return;
        for (uint32_t o = 0; o < problem.num_obs; ++o) {
            const uint32_t i = problem.obs_image[o];
            const Work& w = work[i];
            if (!w.camera) continue;
            const double* X = &problem.points[3 * (size_t)problem.obs_point[o]];
            const Pose& pose = w.world_to_camera;
            const Vec3 p = mul(pose.R, Vec3{X[0], X[1], X[2]}) + pose.t;
            const double r = std::hypot(p.x, p.y);
            const double s = r ? std::atan2(r, p.z) / r : 0;
            if (w.camera->model == CamModel::ThinPrismFisheye)
                addGram<true>(*w.camera, s * p.x, s * p.y, w.prior->precision, w.prior->count);
            else
                addGram<false>(*w.camera, s * p.x, s * p.y, w.prior->precision, w.prior->count);
        }
        for (const Work& w : work) {
            if (w.camera && !precision(*w.circle, *w.prior)) {
                slog::warn(slog::Tag::Map, spirula::i18n::msg::sfm::lens_prior_singular, {w.camera->id});
                w.prior->count = 0;
            }
        }
        auto& priors = problem.intrinsics_priors;
        priors.erase(std::remove_if(priors.begin(), priors.end(), [](const auto& p) { return p.count == 0; }),
                     priors.end());
    }

private:
    static size_t lower(size_t row, size_t col) { return row * (row + 1) / 2 + col; }

    static Pose unpackForSupport(const double* packed) {
        Pose pose;
        bacpu::angleAxisMatrix(packed, pose.R.data());
        pose.t = {packed[3], packed[4], packed[5]};
        return pose;
    }

    template <bool Thin, size_t N>
    static void addGram(const Camera& c, double x, double y, std::array<double, N>& gram, size_t n) {
        const double r2 = x*x + y*y;
        const double radial = 1 + r2 * (c.k1 + r2 * (c.k2 + r2 * (c.k3 + r2 * c.k4)));
        const double xr = x * r2, yr = y * r2;
        const double r4 = r2 * r2;
        constexpr size_t width = Thin ? 10 : 6;
        double u[width] = {x * radial, 0, c.fx * xr, c.fx * xr * r2};
        double v[width] = {0, y * radial, c.fy * yr, c.fy * yr * r2};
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
        int used_spokes = 0;
        for (int j = 0; j < spokes; ++j) {
            const double az = 2 * M_PI * j / spokes;
            const double x = std::cos(az), y = std::sin(az);
            auto outside = [&](double theta) {
                const double s = std::sin(theta);
                const Vec2 p = c.project({s * x, s * y, std::cos(theta)});
                const double dx = p.x - center.x, dy = p.y - center.y;
                return !(dx*dx + dy*dy <= r*r);
            };
            auto boundary = [&](double lo, double hi, bool leaving) {
                for (int step = 0; step < 16; ++step) {
                    const double theta = 0.5 * (lo + hi);
                    (outside(theta) == leaving ? hi : lo) = theta;
                }
                return leaving ? lo : hi;
            };
            int i = 1;
            double start = 0;
            if (outside(0)) {
                while (i <= samples && outside(cap * i / samples)) ++i;
                if (i > samples) continue;
                start = boundary(cap * (i - 1) / samples, cap * i / samples, false);
                ++i;
            }
            double edge = cap;
            for (; i <= samples; ++i) {
                const double hi = cap * i / samples;
                if (!outside(hi)) continue;
                edge = boundary(cap * (i - 1) / samples, hi, true);
                break;
            }
            if (edge <= start) continue;
            ++used_spokes;
            for (int ring = 1; ring <= rings; ++ring) {
                const double theta = start + (edge - start) * ring / rings;
                addGram<Thin>(c, theta * x, theta * y, gram, Thin ? 10 : 6);
            }
        }
        if (used_spokes)
            for (double& v : gram) v /= rings * used_spokes;
        return gram;
    }

    bool precision(const Gram& C, BAProblem::IntrinsicsPrior& prior) const {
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
                    if (!(x > 0) || !std::isfinite(x)) return false;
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
                if (!std::isfinite(x)) return false;
                const double weighted = observations_ * x;
                // Leave room for LM damping and squared terms in the solve.
                if (std::abs(weighted) > 1e100) throwWeightError();
                prior.precision[lower(a, b)] = weighted;
            }
        return true;
    }

    static constexpr int kMaxObservations = 1'000'000;

    [[noreturn]] static void throwWeightError() {
        throw std::overflow_error(spirula::i18n::format(spirula::i18n::msg::sfm::lens_prior_weight,
                                                       {"SS_SFM_LENS_PRIOR", kMaxObservations}));
    }

    double observations_;
    const std::map<uint32_t, Camera>& defaults_;
    std::map<uint32_t, Parent> parents_;
    std::map<uint32_t, const Parent*> by_camera_;
};

}  // namespace sfm
