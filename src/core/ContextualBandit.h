#pragma once
// Online contextual bandit that picks the fastest of a few launch variants
// from measured GPU time, per context key, with no calibration phase: Gaussian
// Thompson sampling with exponential forgetting, warmup-noise decay, forced
// init (first sample per arm discarded) and staleness re-probes. Shape from
// vksplat's ThompsonSamplingScheduler; each key owns its arm table so a
// crossover between keys is not averaged away. Host-only, header-only.
// Users: BilagridBwdSelector.h, backend/vulkan/FloatAddSelector.h.

#include <cmath>
#include <cstdint>
#include <map>
#include <random>
#include <utility>
#include <vector>

namespace spirula {

struct BanditParams {
    double initial_noise = 1.0;  // ms; injected exploration std, decays
    // Re-probe a competitive arm at least this often (updates): insurance
    // against drift, infrequent so a losing arm does not tax the steady state.
    int max_no_update = 1500;
    double adapt_tau = 1000.0;   // forgetting time constant (updates)
    double warmup_tau = 8.0;     // per-key noise decay constant (updates)
    int min_count = 2;           // forced warm samples per arm before TS
    // Re-probe only arms whose trusted mean is within this factor of the best.
    double reprobe_factor = 8.0;
    uint64_t seed = 42;
};

template <typename Key>
class ContextualBandit {
public:
    struct Stat {
        double count = 0.0, sum = 0.0, sum2 = 0.0;
        int num_no_update = 0;
        bool warmed = false;  // dispatched at least once (first sample dropped)
        double mean() const { return count > 0.0 ? sum / count : 0.0; }
        double var_mean() const {
            if (count < 2.0) return 0.0;
            double v = (sum2 / count - mean() * mean()) / (count - 1.0);
            return v > 0.0 ? v : 0.0;
        }
        double stdev_mean(double noise) const {
            return std::sqrt(var_mean() + noise * noise);
        }
    };

    // `opt_in[i]`: arm i is never explored, only reachable through pin().
    ContextualBandit(std::vector<bool> opt_in, BanditParams p)
        : opt_in_(std::move(opt_in)),
          params_(p),
          adapt_beta_(std::exp(-1.0 / p.adapt_tau)),
          warmup_beta_(std::exp(-1.0 / p.warmup_tau)),
          rng_(p.seed) {}

    int num_arms() const { return (int)opt_in_.size(); }
    const BanditParams& params() const { return params_; }

    // -1 unpins. A pinned bandit still tracks keys.
    void pin(int arm) { forced_arm_ = arm >= 0 && arm < num_arms() ? arm : -1; }
    bool pinned() const { return forced_arm_ >= 0; }
    int forced_arm() const { return forced_arm_; }
    size_t num_keys() const { return table_.size(); }

    // Arm index for the next launch at `key`.
    int sample(const Key& key) {
        Bucket& bk = bucket(key);
        if (forced_arm_ >= 0) return forced_arm_;
        const int n = num_arms();

        // Forced init: uniform reservoir pick among under-sampled arms.
        {
            int n_new = 0, pick = -1;
            for (int i = 0; i < n; i++) {
                if (opt_in_[i]) continue;
                if (bk.arms[i].count < params_.min_count) {
                    std::uniform_int_distribution<int> d(0, n_new);
                    if (d(rng_) == 0) pick = i;
                    n_new++;
                }
            }
            if (pick >= 0) return pick;
        }

        // Staleness: the most stale arm, unless trusted and far behind the
        // best, so a catastrophic arm never eats runtime on re-probes.
        {
            bool have_best = false;
            double best_mean = 0.0;
            for (int i = 0; i < n; i++) {
                if (bk.arms[i].count <= 0.0) continue;
                double m = bk.arms[i].mean();
                if (!have_best || m < best_mean) { best_mean = m; have_best = true; }
            }
            int stale = -1, worst = params_.max_no_update - 1;
            for (int i = 0; i < n; i++) {
                if (opt_in_[i]) continue;
                if (bk.arms[i].num_no_update <= worst) continue;
                if (have_best && bk.arms[i].count >= params_.min_count &&
                    bk.arms[i].mean() > best_mean * params_.reprobe_factor)
                    continue;
                worst = bk.arms[i].num_no_update;
                stale = i;
            }
            if (stale >= 0) return stale;
        }

        // Thompson draw: one Gaussian per arm, the lowest predicted cost wins.
        int best = -1;
        double best_val = 0.0;
        for (int i = 0; i < n; i++) {
            if (opt_in_[i]) continue;
            const Stat& s = bk.arms[i];
            const double deviation = s.stdev_mean(bk.warmup_noise);
            const double v = deviation > 0.0
                ? std::normal_distribution<double>(s.mean(), deviation)(rng_)
                : s.mean();
            if (best < 0 || v < best_val) {
                best_val = v;
                best = i;
            }
        }
        return best < 0 ? 0 : best;
    }

    // Measured GPU time (ms) of a launch of `arm` at `key`.
    void update(const Key& key, int arm, double gpu_ms) {
        if (arm < 0 || arm >= num_arms() || !std::isfinite(gpu_ms) ||
            gpu_ms <= 0.0) return;
        Bucket& bk = bucket(key);
        const int n = num_arms();
        for (int i = 0; i < n; i++)
            if (i != arm) bk.arms[i].num_no_update++;
        bk.arms[arm].num_no_update = 0;

        // An arm's first launch pays pipeline compile / kernel load (first v2
        // on an Intel iGPU: ~6900 ms vs ~2000 ms steady). Forced init refills.
        if (!bk.arms[arm].warmed) {
            bk.arms[arm].warmed = true;
            return;
        }

        for (int i = 0; i < n; i++) {
            Stat& s = bk.arms[i];
            if (s.count > params_.min_count) {
                double factor = adapt_beta_;
                double floor = params_.min_count / s.count;
                if (floor > factor) factor = floor;  // keep min_count samples
                s.count *= factor;
                s.sum *= factor;
                s.sum2 *= factor;
            }
        }
        bk.warmup_noise *= warmup_beta_;
        Stat& c = bk.arms[arm];
        c.count += 1.0;
        c.sum += gpu_ms;
        c.sum2 += gpu_ms * gpu_ms;
    }

    // Lowest empirical mean (no draw), the pin if pinned, -1 for a new key.
    int best_known(const Key& key) const {
        if (forced_arm_ >= 0) return forced_arm_;
        auto it = table_.find(key);
        return it == table_.end() ? -1 : best_of(it->second.arms);
    }

    double arm_mean(const Key& key, int arm) const {
        auto it = table_.find(key);
        if (it == table_.end() || arm < 0 || arm >= (int)it->second.arms.size())
            return 0.0;
        return it->second.arms[arm].mean();
    }

    // f(key, arm stats, best arm by mean or -1) for every key, in key order.
    template <typename F>
    void for_each_key(F&& f) const {
        for (const auto& kv : table_)
            f(kv.first, kv.second.arms, best_of(kv.second.arms));
    }

private:
    struct Bucket {
        std::vector<Stat> arms;
        double warmup_noise;
    };

    static int best_of(const std::vector<Stat>& arms) {
        int best = -1;
        double best_mean = 0.0;
        for (int i = 0; i < (int)arms.size(); i++) {
            if (arms[i].count <= 0.0) continue;
            double m = arms[i].mean();
            if (best < 0 || m < best_mean) {
                best_mean = m;
                best = i;
            }
        }
        return best;
    }

    Bucket& bucket(const Key& key) {
        auto it = table_.find(key);
        if (it != table_.end()) return it->second;
        Bucket bk;
        bk.arms.resize(opt_in_.size());
        bk.warmup_noise = params_.initial_noise;
        return table_.emplace(key, std::move(bk)).first->second;
    }

    std::vector<bool> opt_in_;
    BanditParams params_;
    double adapt_beta_;
    double warmup_beta_;
    std::map<Key, Bucket> table_;
    std::mt19937_64 rng_;
    int forced_arm_ = -1;
};

}  // namespace spirula
