#pragma once

// ValidationTracker -- held-out validation scores and early-stop state. Pure CPU
// so host tests can exercise patience, the gain rule, coarse progressive
// resolution stages and non-finite scores without a GPU.

#include <algorithm>
#include <cmath>
#include <limits>
#include <string>

namespace spirula {

// Which scores must stall for a check to count as no gain.
enum class EarlyStopMetric { Psnr, Ssim, Both, Either };

inline EarlyStopMetric early_stop_metric_of(const std::string& name) {
    if (name == "ssim") return EarlyStopMetric::Ssim;
    if (name == "both") return EarlyStopMetric::Both;
    if (name == "either") return EarlyStopMetric::Either;
    return EarlyStopMetric::Psnr;
}

struct ValidationMetrics {
    int   step = 0;
    float psnr = 0.0f;
    float ssim = 0.0f;
    float l1 = 0.0f;
    int   views = 0;
};

struct ValidationUpdate {
    bool tracked = false;      // at full resolution, so compared with the best
    bool improved = false;
    bool should_stop = false;
    bool coarse_reset = false;
};

class ValidationTracker {
public:
    ValidationTracker(int patience = 0, float psnr_delta = 0.0f, float ssim_delta = 0.0f,
                      EarlyStopMetric metric = EarlyStopMetric::Psnr)
        : _patience(std::max(0, patience)), _psnr_delta(clean_delta(psnr_delta)),
          _ssim_delta(clean_delta(ssim_delta)), _metric(metric) {}

    int patience() const { return _patience; }

    ValidationUpdate observe(int step, float psnr, float ssim, int divisor = 1) {
        ValidationUpdate u;
        last_psnr = psnr;
        last_ssim = ssim;
        // Progressive resolution trains on smaller images first; patience
        // counts only once training reaches full resolution.
        if (divisor > 1) {
            stale_checks = 0;
            last_divisor = divisor;
            return u;
        }
        u.coarse_reset = last_divisor > 1;
        if (u.coarse_reset) stale_checks = 0;
        last_divisor = divisor;
        u.tracked = true;

        if (combine(gains(psnr, best_psnr, _psnr_delta), gains(ssim, best_ssim, _ssim_delta))) {
            has_best = true;
            best_step = step;
            best_psnr = psnr;
            best_ssim = ssim;
            stale_checks = 0;
            u.improved = true;
            return u;
        }
        ++stale_checks;
        if (_patience > 0 && stale_checks >= _patience) {
            stopped = true;
            u.should_stop = true;
        }
        return u;
    }

    // Whether scores at least match the best under the same rule, so a final
    // model that does is kept rather than replaced by the best one. NaN fails.
    bool holds_up(float psnr, float ssim) const {
        return !has_best || combine(psnr >= best_psnr, ssim >= best_ssim);
    }

    bool  has_best = false;
    int   best_step = 0;
    float best_psnr = -std::numeric_limits<float>::infinity();
    float best_ssim = -std::numeric_limits<float>::infinity();
    int   stale_checks = 0;
    bool  stopped = false;
    int   last_divisor = 0;
    float last_psnr = 0.0f;
    float last_ssim = 0.0f;

private:
    static float clean_delta(float d) { return std::isfinite(d) && d > 0.0f ? d : 0.0f; }
    // At least `delta` up, or any rise at 0; NaN and inf - inf never gain.
    static bool gains(float now, float best, float delta) {
        return delta > 0.0f ? now - best >= delta : now > best;
    }
    bool combine(bool psnr, bool ssim) const {
        switch (_metric) {
            case EarlyStopMetric::Ssim:   return ssim;
            case EarlyStopMetric::Both:   return psnr || ssim;   // no gain: both stall
            case EarlyStopMetric::Either: return psnr && ssim;   // no gain: either stalls
            default:                      return psnr;
        }
    }

    int   _patience = 0;
    float _psnr_delta = 0.0f;
    float _ssim_delta = 0.0f;
    EarlyStopMetric _metric = EarlyStopMetric::Psnr;
};

}  // namespace spirula
