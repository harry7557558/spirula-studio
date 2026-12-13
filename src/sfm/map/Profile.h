// Lightweight wall-clock accumulators for mapper profiling (host-time work,
// src/sfm/README.md "The mapper is the stage that is left"). Zero-dependency,
// always compiled; reporting is opt-in via SS_SFM_MAP_PROF=1 so normal runs
// produce identical output.
#pragma once

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include "core/Env.h"
#include "sfm/core/Log.h"

namespace sfm {

template <typename T>
struct ProfCounter : std::atomic<T> {
    constexpr explicit ProfCounter(T value) : std::atomic<T>(value) {}
    ProfCounter(const ProfCounter& other) : ProfCounter(other.load(std::memory_order_relaxed)) {}
};

// An accumulator several threads may add to. The atom phase reconstructs
// clusters concurrently (sfm/map/Atoms.h) and every one of them runs the same
// instrumented code, so a plain `double +=` here is a data race in every
// bottom-up run. std::atomic<double>::fetch_add is C++20; the compare-exchange
// loop is what C++17 offers, and it is uncontended in practice -- one add per
// phase per call, against work measured in milliseconds.
class ProfAcc {
public:
    ProfAcc& operator+=(double v) {
        double cur = v_.load(std::memory_order_relaxed);
        while (!v_.compare_exchange_weak(cur, cur + v, std::memory_order_relaxed)) {}
        return *this;
    }
    double get() const { return v_.load(std::memory_order_relaxed); }

private:
    ProfCounter<double> v_{0};
};

struct MapProf {
    // mapper host phases
    ProfAcc init_seed;   // initialize(): seed search incl. two-view RANSAC
    ProfAcc seed_geom;   // two-view worker time, inside seed search
    ProfAcc bootstrap;   // inclusive: may seed, grow and refine trial models
    ProfAcc choose;      // chooseNextImages(): ranking candidates
    ProfAcc reg;         // registerImage(): PnP RANSAC + refine + recount
    ProfAcc reg_frame, reg_predicted, reg_single;
    ProfAcc gather_frame, gather_single;
    ProfAcc pnp_frame, pnp_single;
    ProfAcc reg_frame_tri;
    ProfAcc tri;         // triangulateForImage() during growth
    ProfAcc retri;       // completeAndRetriangulate()
    ProfAcc merge;       // mergeTracks(), inside the above
    ProfAcc merge_propose;  // ... its parallel candidate walk and checks (wall time)
    ProfAcc merge_check;    // ... fusion checks run serially
    ProfAcc merge_commit;   // ... applying accepted fusions
    ProfAcc filter;      // sanitizeCameras + filterPoints + filterImages
    ProfAcc snapshot;    // checkedRefine() reconstruction copy
    ProfAcc snapshot_restore, snapshot_release;
    ProfAcc rig_calibration, rig_completion, rig_snap;
    ProfAcc setup, graph_build, graph_spill;
    ProfAcc model_reset, model_adopt, model_snapshot, lens_split, prior_factors, observation_count;
    ProfAcc seam_scan;
    ProfAcc audit_check;  // audit(): poseContradicted over every registered image
    ProfAcc audit_fix;    // ... and everything after it, incl. the refinement
    // global BA, split (sfm/map/Bundle.h)
    ProfAcc ba_build;    // BAProblem assembly from the Reconstruction
    ProfAcc ba_init;     // BundleSolver ctor + init (device + pipelines + upload)
    ProfAcc ba_solve;    // solver.solve()
    ProfAcc ba_write;    // download + writeback
    ProfCounter<long> n_ba{0}, n_ba_iters{0}, n_choose{0}, n_reg_try{0}, n_reg_ok{0};
    ProfCounter<long> n_seed_geom{0};  // two-view RANSACs run (cache misses)
    ProfCounter<long> n_merged{0};  // observations absorbed by track merging
    ProfCounter<uint64_t> track_completed{0}, track_created{0}, track_removed{0};
    ProfCounter<uint64_t> fusion_cap{0}, fusion_clash{0}, fusion_error{0}, fusion_angle{0};
    ProfCounter<uint64_t> association_features{0}, association_ambiguous{0};
    ProfCounter<uint64_t> association_changed{0}, association_deferred{0};
    ProfCounter<uint64_t> association_duplicates{0};

    static bool enabled() {
        static bool e = spirula::env("SFM_MAP_PROF") != nullptr;
        return e;
    }

    double accountedSeconds() const {
        return init_seed.get() + choose.get() + reg.get() + tri.get() + retri.get() +
               filter.get() + snapshot.get() + snapshot_restore.get() + snapshot_release.get() +
               audit_check.get() + rig_calibration.get() + rig_completion.get() + rig_snap.get() +
               setup.get() + model_reset.get() + model_adopt.get() + model_snapshot.get() +
               lens_split.get() + prior_factors.get() + observation_count.get() +
               ba_build.get() + ba_init.get() +
               ba_solve.get() + ba_write.get();
    }

    std::optional<MapProf> capture() const {
        if (!enabled()) return std::nullopt;
        return *this;
    }

    void report(double total_s, const std::optional<MapProf>& begin, bool wall_budget,
                const char* what = "mapper", double prepare_s = 0, double assembly_s = 0) const {
        if (!begin) return;
        const MapProf& start = *begin;
        const MapProf end = *this;
        auto seconds = [&](ProfAcc MapProf::*field) {
            return (end.*field).get() - (start.*field).get();
        };
        auto count = [&](auto field) {
            return (end.*field).load(std::memory_order_relaxed) -
                   (start.*field).load(std::memory_order_relaxed);
        };
        const double snapshot_s = seconds(&MapProf::snapshot);
        const double merge_s = seconds(&MapProf::merge);
        const double audit_check_s = seconds(&MapProf::audit_check);
        const double audit_fix_s = seconds(&MapProf::audit_fix);
        const double build_s = seconds(&MapProf::ba_build), init_s = seconds(&MapProf::ba_init);
        const double solve_s = seconds(&MapProf::ba_solve), write_s = seconds(&MapProf::ba_write);
        const double accounted = end.accountedSeconds() - start.accountedSeconds() + prepare_s + assembly_s;
        slog::diag(slog::Tag::Map, "[prof] %s total %.2f s, accounted %.2f s (%.0f%%)\n"
                   "[prof]   seed search   %8.2f s  (two-view %.2f worker-s over %ld pair(s))\n"
                   "[prof]   focal bootstrap (inclusive) %.2f s\n"
                   "[prof]   choose-next   %8.2f s  (%ld calls)\n"
                   "[prof]   register      %8.2f s  (%ld tries, %ld ok)\n"
                   "[prof]   triangulate   %8.2f s\n"
                   "[prof]   retriangulate %8.2f s  (of which merge %.2f s, %ld obs absorbed)\n"
                   "[prof]   filter        %8.2f s\n"
                   "[prof]   snapshot      %8.2f s\n"
                   "[prof]   audit         %8.2f s  (check %.2f + repair and refine %.2f)\n"
                   "[prof]   BA            %8.2f s  (%ld calls, %ld LM iters): "
                   "build %.2f + init %.2f + solve %.2f + write %.2f",
                   what, total_s, accounted, total_s > 0 ? 100.0 * accounted / total_s : 0.0,
                   seconds(&MapProf::init_seed), seconds(&MapProf::seed_geom),
                   count(&MapProf::n_seed_geom), seconds(&MapProf::bootstrap), seconds(&MapProf::choose),
                   count(&MapProf::n_choose), seconds(&MapProf::reg), count(&MapProf::n_reg_try),
                   count(&MapProf::n_reg_ok), seconds(&MapProf::tri), seconds(&MapProf::retri), merge_s,
                   count(&MapProf::n_merged), seconds(&MapProf::filter), snapshot_s,
                   audit_check_s + audit_fix_s, audit_check_s, audit_fix_s,
                   build_s + init_s + solve_s + write_s, count(&MapProf::n_ba), count(&MapProf::n_ba_iters),
                   build_s, init_s, solve_s, write_s);
        if (wall_budget)
            slog::diag(slog::Tag::Map,
                       "[prof]   pipeline: prepare %.3f s, assembly outside listed work %.3f s; "
                       "unattributed %.3f s",
                       prepare_s, assembly_s, total_s - accounted);
        slog::diag(slog::Tag::Map,
                   "[prof]   registration: joint frame %.3f s (gather %.3f, PnP and gates %.3f, "
                   "rig-mate triangulation %.3f), predicted frame %.3f s, single lens %.3f s "
                   "(gather %.3f, PnP and gates %.3f)",
                   seconds(&MapProf::reg_frame), seconds(&MapProf::gather_frame),
                   seconds(&MapProf::pnp_frame), seconds(&MapProf::reg_frame_tri),
                   seconds(&MapProf::reg_predicted), seconds(&MapProf::reg_single),
                   seconds(&MapProf::gather_single), seconds(&MapProf::pnp_single));
        slog::diag(slog::Tag::Map,
                   "[prof]   rig: calibration %.3f s, completion outside registration and seed "
                   "%.3f s, pose snap %.3f s",
                   seconds(&MapProf::rig_calibration), seconds(&MapProf::rig_completion),
                   seconds(&MapProf::rig_snap));
        slog::diag(slog::Tag::Map,
                   "[prof]   rollback: copy %.3f s, restore %.3f s, release %.3f s",
                   snapshot_s, seconds(&MapProf::snapshot_restore), seconds(&MapProf::snapshot_release));
        slog::diag(slog::Tag::Map,
                   "[prof]   lifecycle: setup %.3f s (graph build %.3f, spill %.3f), reset %.3f s, "
                   "adopt %.3f s, export snapshot %.3f s, lens split %.3f s, prior factors %.3f s, "
                   "observation count %.3f s",
                   seconds(&MapProf::setup), seconds(&MapProf::graph_build),
                   seconds(&MapProf::graph_spill), seconds(&MapProf::model_reset),
                   seconds(&MapProf::model_adopt), seconds(&MapProf::model_snapshot),
                   seconds(&MapProf::lens_split), seconds(&MapProf::prior_factors),
                   seconds(&MapProf::observation_count));
        const double propose_s = seconds(&MapProf::merge_propose);
        const double check_s = seconds(&MapProf::merge_check);
        const double commit_s = seconds(&MapProf::merge_commit);
        slog::diag(slog::Tag::Map,
                   "[prof]   fusion: propose %.2f s, checks %.2f s, commit %.2f s, walk %.2f s",
                   propose_s, check_s, commit_s, merge_s - propose_s - check_s - commit_s);
        slog::diag(slog::Tag::Map,
                   "[tracks] completed %llu created %llu removed %llu | fusion refusals "
                   "cap %llu clash %llu reprojection %llu angle %llu | associations "
                   "features %llu ambiguous %llu changed %llu deferred %llu duplicates %llu",
                   (unsigned long long)count(&MapProf::track_completed),
                   (unsigned long long)count(&MapProf::track_created),
                   (unsigned long long)count(&MapProf::track_removed),
                   (unsigned long long)count(&MapProf::fusion_cap),
                   (unsigned long long)count(&MapProf::fusion_clash),
                   (unsigned long long)count(&MapProf::fusion_error),
                   (unsigned long long)count(&MapProf::fusion_angle),
                   (unsigned long long)count(&MapProf::association_features),
                   (unsigned long long)count(&MapProf::association_ambiguous),
                   (unsigned long long)count(&MapProf::association_changed),
                   (unsigned long long)count(&MapProf::association_deferred),
                   (unsigned long long)count(&MapProf::association_duplicates));
    }
};

inline MapProf g_map_prof;

class ProfClock {
public:
    using Clock = std::chrono::steady_clock;

    explicit ProfClock(bool enabled = MapProf::enabled())
        : start_(enabled ? Clock::now() : Clock::time_point{}) {}

    double elapsed() const {
        return start_ == Clock::time_point{} ? 0 :
               std::chrono::duration<double>(Clock::now() - start_).count();
    }

private:
    Clock::time_point start_;
};

class ProfTimer {
public:
    explicit ProfTimer(ProfAcc& acc, bool enabled = MapProf::enabled())
        : acc_(acc), clock_(enabled) {}
    ~ProfTimer() { stop(); }

    void start() { clock_ = ProfClock(); }
    void stop() {
        if (double secs = clock_.elapsed()) acc_ += secs;
        clock_ = ProfClock(false);
    }

private:
    ProfAcc& acc_;
    ProfClock clock_;
};

}  // namespace sfm
