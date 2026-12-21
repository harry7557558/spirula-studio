// Bundle adjustment on the host, for a device that cannot run the fp64 kernels.
// Same problem, same LM loop and the same two linear solvers as sfm/ba/Solver.h;
// only where the arithmetic happens changes. Parameters live in the BAProblem's
// own vectors, so there is nothing to upload or read back.
//
// The parallel decomposition and what it rests on: README.md, "Host fallback".
#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <limits>
#include <memory>
#include <new>
#include <string>
#include <vector>

#if defined(__SSE2__) || defined(_M_X64)
#include <emmintrin.h>
#endif

#include "sfm/ba/CpuCamera.h"
#include "sfm/ba/CpuDense.h"
#include "sfm/ba/CpuParallel.h"
#include "sfm/ba/GradientNorm.h"
#include "sfm/ba/Options.h"
#include "sfm/ba/Priors.h"
#include "sfm/ba/Problem.h"
#include "core/Env.h"
#include "core/HostMemory.h"
#include "sfm/core/Cancel.h"
#include "sfm/core/Log.h"

namespace bacpu {

class Solver {
    static constexpr uint32_t kCamBlk = kMaxCamDof * (kMaxCamDof + 1) / 2;
    static constexpr uint32_t kDenseMaxDim = 8192;
    // CG stays faster up to csec/dsec ~4 on 8 threads and past 5 on a 16-thread
    // laptop; 2 leaves room for hosts where dense is relatively quicker (README).
    static constexpr double kAutoCgCostFactor = 2.0;
    static constexpr uint32_t kNoSlot = 0xFFFFFFFFu;
    static uint32_t pidx(uint32_t r, uint32_t c) { return r * (r + 1) / 2 + c; }

public:
    Solver(BAProblem& P, const SolverOptions& opt) : P_(P), opt_(opt) {}

    void init() {
        n_ = P_.n_dim;
        poseDim_ = P_.pose_dim;
        nImg_ = P_.num_images;
        nPts_ = P_.num_points;
        nObs_ = P_.num_obs;
        pool_ = &Pool::get();
        nthreads_ = opt_.threads > 0 ? std::min(opt_.threads, pool_->width()) : pool_->width();
        lossParam_ = opt_.loss_param;

        buildImageTables();
        decidePaths();
        allocate();
        if (useCG_ && !P_.intrinsics_priors.empty()) {
            priorImage_.resize(P_.groups.size());
            for (uint32_t i = 0; i < nImg_; ++i) priorImage_[P_.image_group[i]] = i;
        }
        hasPriors_ = P_.priors && !P_.priors->empty();
        if (hasPriors_) {
            prior_.init(P_);
            hasPriors_ = !prior_.empty();
        }
        absCentres_ = hasPriors_ && prior_.hasAbsoluteCentres();

        stats_.vram_mb = allocatedMB();
        stats_.solver = useCG_ ? (haveFallback_ ? "cg+fallback" : "cg") : "dense";
        stats_.jac32 = jac32_;
        if (opt_.verbose)
            sfm::slog::diag(sfm::slog::Tag::Map,
                            "[cpu] n_dim = %u, solver = %s, threads = %d, RAM = %.1f MB",
                       n_,
                       stats_.solver, nthreads_, stats_.vram_mb);
    }

    double computeCost() {
        double total = 0;
        const int nt = taskCount(nObs_, 1 << 14, nthreads_);
        part_.assign(nt, 0.0);
        withLoss(opt_.loss, [&](auto L) {
            using LT = decltype(L);
            pool_->run(nt, nthreads_, [&](int t, int) {
                int64_t lo, hi;
                taskRange(nObs_, nt, t, lo, hi);
                double c = 0;
                for (int64_t o = lo; o < hi; o++) {
                    const uint32_t img = P_.obs_image[o], pt = P_.obs_point[o];
                    withModel(model_[img], [&](auto M) {
                        double r[2];
                        const double* pose = &P_.poses[6 * (size_t)frame_[img]];
                        if (eoff_[img] == kNoSlot)
                            residual<decltype(M)>(pose, &P_.intr[ioff_[img]],
                                                  &P_.points[3 * (size_t)pt], &P_.obs_xy[2 * o], r);
                        else
                            residualRig<decltype(M)>(pose, &P_.exts[eoff_[img]], &P_.intr[ioff_[img]],
                                                     &P_.points[3 * (size_t)pt], &P_.obs_xy[2 * o],
                                                     r);
                        c += 0.5 * LT::cost(r[0] * r[0] + r[1] * r[1], lossParam_);
                    });
                }
                part_[t] = c;
            });
        });
        for (double v : part_) total += v;
        lastPrior_ = hasPriors_ ? prior_.cost(P_, P_.poses.data(), P_.exts.data()) : 0.0;
        const double cost = total + lastPrior_;
        return P_.intrinsics_priors.empty() ? cost : cost + intrinsicsPriorCost();
    }

    void solve() {
        auto t0 = std::chrono::high_resolution_clock::now();
        double damping = opt_.init_damping;
        double cost = computeCost();
        double prior = lastPrior_;
        stats_.initial_cost = cost;
        stats_.prior_initial = prior;
        int noimprov = 0;

        bool reuse = false;  // after a reject, the assembly still matches the params
        double reject_mult = 2.0;
        int consec_fallbacks = 0;
        for (int it = 0; it < opt_.max_iters; it++) {
            sfm::cancel::check();
            if (opt_.verbose)
                sfm::slog::diag(sfm::slog::Tag::Map, "iter %3d: cost = %.9e, damping = %.3g%s", it,
                                cost,
                           damping,
                           reuse ? " (reuse)" : "");
            const bool cg = useCG_;
            // as sfm/ba/Solver.h: A_c when CG is slow, rebuilt every third
            // solve or once the damping has moved tenfold
            tcUse_ = cg && tcN_ && !tcOff_ && lastCg_ > kTcMinIters;
            tcBuild_ = tcUse_ && (!tcHave_ || tcAge_ >= 2 ||
                                  std::fabs(std::log(damping / tcLambda_)) > std::log(10.0));
            if (tcBuild_) {
                tcHave_ = true;
                tcAge_ = 0;
                tcLambda_ = damping;
            } else if (tcUse_) {
                tcAge_++;
            }
            double newCost = iterate(damping, reuse, cg);
            if (stats_.gradient_stop) {
                stats_.iterations = it;
                break;
            }
            // as sfm/ba/Solver.h: a CG that stopped before its first step is
            // retried without the coarse correction, then taken as a failed step
            if (cg && cgIters_ == 0 && !cgConverged_ && tcUse_) {
                tcUse_ = tcBuild_ = false;
                restore();
                newCost = iterate(damping, true, cg);
                if (cgIters_ > 0 || cgConverged_) {
                    tcOff_ = true;
                    sfm::slog::diag(sfm::slog::Tag::Map,
                                    "[cpu] coarse correction broke down; continuing without it");
                }
            }
            if (cg && cgIters_ == 0 && !cgConverged_)
                newCost = std::numeric_limits<double>::infinity();
            stats_.iterations = it + 1;

            if (cg) {
                stats_.cg_solves++;
                stats_.cg_iters_total += cgIters_;
                lastCg_ = cgConverged_ ? cgIters_ : 1e9;
                if (cgConverged_) {
                    consec_fallbacks = 0;
                    cgMaxit_ = std::min<uint32_t>(
                        std::max<uint32_t>((uint32_t)(1.5 * cgIters_) + 8, 16),
                        (uint32_t)opt_.cg_max_iters);
                } else {
                    const uint32_t usedCap = cgMaxit_;
                    cgMaxit_ = (uint32_t)opt_.cg_max_iters;
                    // a truncated-CG step is still a damped descent step
                    const bool stepOk = std::isfinite(newCost) && newCost <= cost * (1.0 + opt_.rtol);
                    if (stepOk) consec_fallbacks = 0;
                    if (haveFallback_ && !stepOk) {
                        if (opt_.verbose)
                            sfm::slog::diag(sfm::slog::Tag::Map,
                                       "iter %3d: CG hit %u-iteration cap, dense fallback",
                                       it, usedCap);
                        restore();
                        auto tf = Clock::now();
                        newCost = iterate(damping, true, false);
                        prof_.fallback += lapSince(tf);
                        stats_.cg_fallbacks++;
                        if (++consec_fallbacks >= 3) {
                            useCG_ = false;
                            stats_.solver = "cg->dense";
                            camRows_.reset();
                            camRows32_.reset();
                            camRowOff_ = std::vector<uint64_t>();
                            camPoint_ = std::vector<uint32_t>();
                            camPos_ = std::vector<uint32_t>();
                            tcG_.reset();
                            tcRun_ = std::vector<uint32_t>();
                            if (opt_.verbose)
                                sfm::slog::diag(sfm::slog::Tag::Map,
                                           "[cpu] repeated CG stalls, switching to dense");
                        }
                    }
                }
            }

            const double newPrior = lastPrior_;
            if (std::isfinite(newCost) && newCost <= cost * (1.0 + opt_.rtol)) {
                const LmAccept acc = classifyAccept(opt_, cost, newCost, absCentres_, prior,
                                                    newPrior, stats_.prior_steps);
                if (acc == LmAccept::Tie) {
                    if (++noimprov >= opt_.patience) {
                        cost = newCost;
                        prior = newPrior;
                        break;
                    }
                } else {
                    if (acc == LmAccept::Improved) noimprov = 0;
                    else stats_.prior_steps++;
                    damping = std::max(damping / 3.0, 1e-8);  // kMinDamping in sfm/ba/Solver.h
                }
                cost = newCost;
                prior = newPrior;
                stats_.accepted++;
                reuse = false;
                reject_mult = 2.0;
            } else {
                restore();
                if (!std::isfinite(newCost)) {
                    if (++noimprov >= opt_.patience) break;
                } else
                    noimprov = 0;
                damping *= reject_mult;
                reject_mult = std::min(reject_mult * 2.0, 32.0);
                reuse = true;
            }
        }
        stats_.final_cost = cost;
        stats_.prior_final = prior;
        stats_.final_damping = damping;
        stats_.solve_seconds =
            std::chrono::duration<double>(std::chrono::high_resolution_clock::now() - t0).count();
        if (spirula::env("SFM_MAP_PROF")) {
            sfm::slog::diag(sfm::slog::Tag::Map,
                            "[prof]   cpu ba: jac %.3f prep %.3f schur %.3f linear %.3f "
                       "back %.3f cost %.3f s",
                       prof_.jac, prof_.prep, prof_.schur, prof_.lin, prof_.back, prof_.cost);
            const double vec = prof_.pcg - prof_.gather - prof_.bmul - prof_.scatter -
                               prof_.priorMv - prof_.prec - prof_.coarse;
            sfm::slog::diag(sfm::slog::Tag::Map,
                            "[prof]   cpu ba linear: n %u pcg_runs %u pcg_its %u pcg %.3f "
                            "gather %.3f bmul %.3f scatter %.3f prior %.3f prec %.3f coarse %.3f "
                            "vec %.3f dense_solves %u dprior %.3f factor %.3f tri %.3f "
                            "fallbacks %d fallback_s %.3f",
                            n_, prof_.pcgRuns, prof_.pcgIts, prof_.pcg, prof_.gather, prof_.bmul,
                            prof_.scatter, prof_.priorMv, prof_.prec, prof_.coarse, vec,
                            prof_.dsolves, prof_.dprior, prof_.dfactor, prof_.dtri,
                            stats_.cg_fallbacks, prof_.fallback);
            uint32_t extImg = 0, intrImg = 0, dofMax = 0;
            uint64_t extObs = 0, intrObs = 0;
            for (uint32_t img = 0; img < nImg_; img++) {
                dofMax = std::max(dofMax, (uint32_t)dof_[img]);
                const uint32_t nobs = P_.cam_obs_ranges[img + 1] - P_.cam_obs_ranges[img];
                if (eoff_[img] != kNoSlot && efree_[img] < 6) extImg++, extObs += nobs;
                withModel(model_[img], [&](auto M) {
                    if (gz_[img] < decltype(M)::kNumIntr) intrImg++, intrObs += nobs;
                });
            }
            const auto estimateStart = Clock::now();
            uint32_t coarseK = tcK_, coarseDim = tcN_;
            uint64_t coarseEntries = tcEntries_;
            // Price CG even when dense was selected; do not install a coarse plan.
            if (!useCG_ && !haveFallback_ && nObs_)
                planCoarse(P_, kTcMaxDim, coarseK, coarseDim, coarseEntries);
            const double dsec = denseSeconds(), csec = cgSeconds();
            const double denseMB = estimateMB(true, false, false, 0, 0);
            const double cgMB = estimateMB(false, true, false, coarseDim, coarseEntries);
            const double bothMB = estimateMB(true, true, false, coarseDim, coarseEntries);
            const double budget = opt_.vram_budget_mb > 0 ? opt_.vram_budget_mb : defaultBudgetMB();
            const double estimateSecs =
                std::chrono::duration<double>(Clock::now() - estimateStart).count();
            sfm::slog::diag(sfm::slog::Tag::Map,
                            "[prof]   cpu ba schur-jac: threads %d n %u shared %u passes %u "
                            "jbackup %.3f jpass %.3f jtask_max %.3f jtask_sum %.3f jtasks %u "
                            "jprior %.3f asms %u szero %.3f spair %.3f stask_max %.3f "
                            "stask_sum %.3f stasks %u sfold %.3f pairs %llu cdiag %.3f cprior %.3f "
                            "cpfac %.3f cbuilds %u cbasis %.3f casm %.3f cfac %.3f centries %llu "
                            "ext_img %u ext_obs %llu intr_img %u intr_obs %llu "
                            "dsec %.17g csec %.17g dofmax %u dense_mb %.17g cg_mb %.17g "
                            "both_mb %.17g budget_mb %.17g fallback_kept %d estimate_s %.6f",
                            nthreads_, n_, m_, prof_.passes, prof_.jbackup, prof_.jpass,
                            prof_.jtaskMax, prof_.jtaskSum, prof_.jtasks, prof_.jprior, prof_.asms,
                            prof_.szero, prof_.spair, prof_.staskMax, prof_.staskSum, prof_.stasks,
                            prof_.sfold, (unsigned long long)prof_.pairs, prof_.cdiag, prof_.cprior,
                            prof_.cpfac, prof_.cbuilds, prof_.cbasis, prof_.casm, prof_.cfac,
                            (unsigned long long)prof_.centries, extImg,
                            (unsigned long long)extObs, intrImg, (unsigned long long)intrObs,
                            dsec, csec, dofMax, denseMB, cgMB, bothMB, budget,
                            haveFallback_, estimateSecs);
        }
    }

    const SolverStats& stats() const { return stats_; }
    const std::vector<double>& lastGradient() const { return gfull_; }
    double lastPointGradientMax() const { return gptMax_; }

    // ---- debug hooks, mirroring BundleSolver's ----

    void assembleOnly(double damping) {
        jacobianPass();
        if (hasPriors_) prior_.assemble(P_, P_.poses.data(), P_.exts.data(), damping, opt_.fix_rotations);
        pointPrep(damping);
        schurAssemble(damping);
        if (hasPriors_) addPriorDense();
        addIntrinsicsTerms(damping, false);
    }
    std::vector<double> packedS() const { return S_.data(); }
    std::vector<double> gradient() const { return g_; }

    double compareStep(double damping) {
        if (!useCG_ || !haveFallback_)
            throw std::runtime_error("step comparison needs --solver cg + fallback on");
        jacobianPass();
        if (hasPriors_) prior_.assemble(P_, P_.poses.data(), P_.exts.data(), damping, opt_.fix_rotations);
        pointPrep(damping);
        cgCamDiag(damping);
        if (hasPriors_) addPriorCg();
        addIntrinsicsTerms(damping, true);
        cgPrecFactor();
        cgIters_ = runPCG((uint32_t)opt_.cg_max_iters);
        std::vector<double> xcg = g_;
        schurAssemble(damping);
        if (hasPriors_) addPriorDense();
        addIntrinsicsTerms(damping, false);
        S_.factorSolve(g_.data(), *pool_, nthreads_);
        double dmax = 0, xmax = 0;
        for (uint32_t i = 0; i < n_; i++) {
            dmax = std::max(dmax, std::fabs(xcg[i] - g_[i]));
            xmax = std::max(xmax, std::fabs(g_[i]));
        }
        const double rel = dmax / std::max(xmax, 1e-300);
        sfm::slog::diag(sfm::slog::Tag::Map,
                   "cmp-step lambda=%g: cg %s in %u iters, |dx_cg - dx_dense|_inf/|dx|_inf = %.3e",
                   damping, cgConverged_ ? "converged" : "hit cap", cgIters_, rel);
        return rel;
    }

private:
    // ================
    // setup
    // ================

    void buildImageTables() {
        dof_.resize(nImg_);
        cols_.resize(nImg_);
        gz_.resize(nImg_);
        icol_.resize(nImg_);
        ioff_.resize(nImg_);
        model_.resize(nImg_);
        frame_.resize(nImg_);
        eoff_.resize(nImg_);
        efree_.resize(nImg_);
        emask_.resize(nImg_);
        std::vector<uint32_t> guse(P_.groups.size(), 0);
        for (uint32_t i = 0; i < nImg_; i++) guse[P_.image_group[i]]++;
        for (uint32_t i = 0; i < nImg_; i++) {
            const BAProblem::Group& g = P_.groups[P_.image_group[i]];
            if (g.model >= (uint32_t)kNumModels)
                throw std::runtime_error("camera model index outside the registry");
            const uint32_t m = P_.image_member[i];
            frame_[i] = P_.image_frame[i];
            eoff_[i] = m == kNoMember ? kNoSlot : P_.members[m].ext_offset;
            efree_[i] = (uint8_t)(m == kNoMember ? 0 : P_.members[m].n_free);
            emask_[i] = (uint8_t)(efree_[i] ? P_.members[m].mask : 0);
            dof_[i] = (uint8_t)(6 + efree_[i] + g.n_intr);
            gz_[i] = (uint8_t)g.n_intr;
            icol_[i] = g.intr_col;
            ioff_[i] = g.intr_offset;
            model_[i] = (uint8_t)g.model;
            imageColumns(P_, i, cols_[i].data());
        }
        exclusive_ = exclusiveGroups(P_);
        if (poseDim_ > n_)
            throw std::runtime_error("BA parameter columns overlap");
        tail_ = n_ - poseDim_;
        // schurPair routes whole column spans, so every member's and group's
        // columns must lie in the tail, disjoint from all others. The builders do so.
        std::vector<std::pair<uint64_t, uint64_t>> spans;
        for (const BAProblem::Member& m : P_.members)
            if (m.n_free) spans.emplace_back(m.ext_col, m.n_free);
        for (const BAProblem::Group& gr : P_.groups)
            if (gr.n_intr) spans.emplace_back(gr.intr_col, gr.n_intr);
        std::sort(spans.begin(), spans.end());
        uint64_t end = poseDim_;
        for (const auto& [c0, n] : spans) {
            if (c0 < end || c0 + n > n_)
                throw std::runtime_error("BA parameter columns overlap");
            end = c0 + n;
        }

        // Rows an image-per-task assembly cannot own outright: a member's
        // extrinsic columns (every frame of the rig touches them) and the
        // columns of an intrinsics group that more than one image refines.
        srow_.assign(tail_, -1);
        sharedCol_.clear();
        exclusiveEnd_ = 0;
        for (const BAProblem::Member& m : P_.members)
            for (uint32_t j = 0; j < m.n_free; j++) {
                srow_[m.ext_col - poseDim_ + j] = (int)sharedCol_.size();
                sharedCol_.push_back(m.ext_col + j);
            }
        for (size_t g = 0; g < P_.groups.size(); g++) {
            const BAProblem::Group& gr = P_.groups[g];
            if (gr.n_intr == 0) continue;
            if (guse[g] < 2) {
                if (guse[g]) exclusiveEnd_ = std::max(exclusiveEnd_, gr.intr_col + gr.n_intr);
                continue;
            }
            for (uint32_t j = 0; j < gr.n_intr; j++) {
                srow_[gr.intr_col - poseDim_ + j] = (int)sharedCol_.size();
                sharedCol_.push_back(gr.intr_col + j);
            }
        }
        m_ = (uint32_t)sharedCol_.size();
        // Preconditioner blocks of the shared partition that several tasks
        // feed: every member's and every group's (buildPrecBlocks' numbering).
        nSharedBlk_ = exclusive_ ? 0 : (uint32_t)(P_.members.size() + P_.groups.size());
    }

    static double defaultBudgetMB() {
        const size_t ram = spirula::totalRamBytes();
        // Half the machine, not nine tenths of it: unlike a GPU heap this is
        // shared with the rest of the pipeline (features, matches, the
        // reconstruction) and with the page cache.
        return ram ? 0.5 * (double)ram / (1024.0 * 1024.0) : 4096.0;
    }

    double estimateMB(bool withDense, bool withCG) const {
        return estimateMB(withDense, withCG, jac32_, tcN_, tcEntries_);
    }

    double estimateMB(bool withDense, bool withCG, bool jac32, uint32_t coarseDim,
                      uint64_t coarseEntries) const {
        const double no = (double)nObs_, np = (double)nPts_, ni = (double)nImg_, n = (double)n_;
        double b = 0;
        b += ((double)P_.jc_total + 6 * no) * (jac32 ? 4 : 8) + 2 * no * 8;  // Jc, Jp, res
        b += (9 + 9 + 3 + 3) * np * 8;                        // App, W, Bp, Bp0
        b += (P_.pose_dim + P_.exts.size() + P_.total_intr + 3 * np) * 8;  // parameter backups
        b += 4 * no + 4 * (ni + 1) + 12 * (no / 1024 + ni);   // obs-by-image CSR + chunks
        b += n * 8;                                           // g
        if (withDense) {
            b += (double)DenseSpd::elems(n_) * 8 + 2.0 * n * DenseSpd::kBlock * 8;
            b += (double)nthreads_ * m_ * n * 8;
        }
        if (withCG && coarseDim)
            b += ((double)DenseSpd::elems(coarseDim) + 2.0 * coarseDim * DenseSpd::kBlock +
                  42.0 * P_.num_frames + coarseDim) * 8 + 8.0 * coarseEntries;
        if (withCG) {
            const double nblk = exclusive_ ? ni : (double)P_.num_frames + nSharedBlk_;
            b += (4 * n + 3 * np) * 8 + (double)kCamBlk * (ni + nblk) * 8 +
                 16.0 * (ni + (double)P_.groups.size()) +
                 (double)nthreads_ * (2.0 * tail_ + nSharedBlk_ * (double)kCamBlk) * 8;
        }
        return b / (1024.0 * 1024.0);
    }

    // One LM iteration of each path in seconds. CG is priced at 20 PCG iterations
    // a solve where mapping averages about 10.
    double denseSeconds() const {
        double t2 = 0;
        for (uint32_t p = 0; p < nPts_; p++) {
            const double t = P_.obs_ranges[p + 1] - P_.obs_ranges[p];
            t2 += t * t;
        }
        double dof2 = 0;
        for (uint32_t i = 0; i < nImg_; i++) dof2 = std::max(dof2, (double)dof_[i] * dof_[i]);
        const double n = n_;
        return 9e-11 * t2 * dof2 + n * n * n / 3e11;
    }
    double cgSeconds() const {
        double dof = 0;
        for (uint32_t i = 0; i < nImg_; i++) dof = std::max(dof, (double)dof_[i]);
        return (7e-9 + 20 * 1.4e-9) * nObs_ * dof;
    }

    void decidePaths() {
        const double budget =
            opt_.vram_budget_mb > 0 ? opt_.vram_budget_mb : defaultBudgetMB();
        const bool cgOk = nObs_ > 0;
        const double denseMB = estimateMB(true, false);
        double cgMB = estimateMB(false, true);
        double bothMB = estimateMB(true, true);

        switch (opt_.solver) {
            case SolverSel::Dense: useCG_ = false; break;
            case SolverSel::CG:
                useCG_ = cgOk;
                if (!cgOk) sfm::slog::diag(sfm::slog::Tag::Map,
                                      "[cpu] warning: no observations, falling back to dense");
                break;
            case SolverSel::Auto:
                useCG_ = cgOk && (n_ > kDenseMaxDim || denseMB > budget ||
                                  cgSeconds() < kAutoCgCostFactor * denseSeconds());
                break;
        }
        if (useCG_ && planCoarse(P_, kTcMaxDim, tcK_, tcN_, tcEntries_)) {
            cgMB = estimateMB(false, true);
            bothMB = estimateMB(true, true);
        }
        haveFallback_ = false;
        if (useCG_)
            haveFallback_ = opt_.cg_fallback == CgFallback::On ||
                            (opt_.cg_fallback == CgFallback::Auto && bothMB <= 0.5 * budget);
        // As the device solver does (Solver.h): Jc and Jp at fp32 when the solve
        // would not fit the budget otherwise, or SS_SFM_BA_JAC32 says.
        const char* jacEnv = spirula::env("SFM_BA_JAC32");
        const double fullMB = (useCG_ ? cgMB : denseMB) + (haveFallback_ ? denseMB : 0);
        jac32_ = jacEnv ? jacEnv[0] == '1' : fullMB > budget;
        if (jac32_) {
            cgMB = estimateMB(false, true);
            bothMB = estimateMB(true, true);
        }
        const double denseNowMB = jac32_ ? estimateMB(true, false) : denseMB;

        if (opt_.verbose)
            sfm::slog::diag(sfm::slog::Tag::Map,
                       "[cpu] RAM estimates: dense %.0f MB, cg %.0f MB (budget %.0f MB)",
                       denseMB, cgMB, budget);
        const double needMB = (useCG_ ? cgMB : denseNowMB) + (haveFallback_ ? denseNowMB : 0);
        if (needMB > budget) {
            if (opt_.over_budget_throws) throw BAOverBudget(needMB, budget);
            sfm::slog::diag(sfm::slog::Tag::Map,
                       "[cpu] warning: the %s solver needs ~%.0f MB and the budget is %.0f MB",
                       useCG_ ? "cg" : "dense", needMB, budget);
        }

        P_.use_pair_schur = false;  // the pair tables are a GPU-only accelerator
        buildCamTables(P_);         // the dense path walks the same per-image lists
        if (useCG_) buildPrecBlocks(P_, exclusive_);
        cgMaxit_ = (uint32_t)opt_.cg_max_iters;
        // CG's caches hold values it can also read in place, so they are left out
        // of the choices above and take only the budget's spare room, rows first.
        const char* cacheEnv = spirula::env("SFM_BA_CPU_CACHE");
        double spareMB = budget - needMB, wantMB = 0;
        auto fits = [&](double mb) {
            wantMB += mb;
            if (cacheEnv) return cacheEnv[0] == '1';
            if (mb > spareMB) return false;
            spareMB -= mb;
            return true;
        };
        const double rowsMB = ((double)P_.jc_total + 6.0 * nObs_) * (jac32_ ? 4 : 8) + 8.0 * nObs_;
        camCache_ = useCG_ && fits(rowsMB / (1024.0 * 1024.0));
        if (tcN_) {
            buildCoarseEntries(P_, tcK_, tcEnt_, tcKey_);
            // Entries name runs; tcRun_ holds each run's first observation.
            std::vector<uint32_t> runOf(nObs_);
            for (uint32_t p = 0; p < nPts_; p++)
                for (uint32_t o = P_.obs_ranges[p]; o < P_.obs_ranges[p + 1]; o++) {
                    if (o == P_.obs_ranges[p] ||
                        frame_[P_.obs_image[o]] / tcK_ != frame_[P_.obs_image[o - 1]] / tcK_)
                        tcRun_.push_back(o);
                    runOf[o] = (uint32_t)tcRun_.size() - 1;
                }
            for (uint32_t& o : tcEnt_) o = runOf[o];
            // coarseBuild() fills every run's G before reading one.
            if (fits(21.0 * 8 * tcRun_.size() / (1024.0 * 1024.0)))
                tcG_.reset(new (std::nothrow) double[21 * tcRun_.size()]);
            const uint32_t nc = tcN_ / 7;
            std::vector<uint64_t> w(nc + 1, 0);
            for (uint32_t c = 0; c < nc; c++)
                w[c + 1] = w[c] + tcK_ + tcKey_[(uint64_t)(c + 1) * (c + 2) / 2] -
                           tcKey_[(uint64_t)c * (c + 1) / 2];
            splitByWeight(w, taskCount((int64_t)w[nc], 1 << 12, nthreads_), tcSplit_);
            frameImg_.assign(P_.num_frames + 1, nImg_);
            for (uint32_t i = nImg_; i-- > 0;) frameImg_[frame_[i]] = i;
            tcA_.init(tcN_);
            tcP_.assign(42 * (size_t)P_.num_frames, 0.0);
            tcY_.assign(tcN_, 0.0);
            tcDiag_.assign(tcN_, 0.0);
        }
        static std::atomic<bool> saidCache{false};
        if (useCG_ && !cacheEnv && (!camCache_ || (tcN_ && !tcG_)) && !saidCache.exchange(true))
            sfm::slog::diag(sfm::slog::Tag::Map,
                            "[cpu] a CG solve's %.0f MB of caches did not fit beside its ~%.0f MB "
                            "in the %.0f MB budget; it reads Jacobians in place, more slowly, "
                            "whenever that is so",
                            wantMB, needMB, budget);
    }

    void allocate() {
        if (jac32_) {
            Jc32_.assign(P_.jc_total, 0.0f);
            Jp32_.assign(6 * (size_t)nObs_, 0.0f);
        } else {
            Jc_.assign(P_.jc_total, 0.0);
            Jp_.assign(6 * (size_t)nObs_, 0.0);
        }
        res_.assign(2 * (size_t)nObs_, 0.0);
        App_.assign(9 * (size_t)nPts_, 0.0);
        W_.assign(9 * (size_t)nPts_, 0.0);
        Bp_.assign(3 * (size_t)nPts_, 0.0);
        Bp0_.assign(3 * (size_t)nPts_, 0.0);
        g_.assign(n_, 0.0);
        poses0_ = P_.poses;
        exts0_ = P_.exts;
        intr0_ = P_.intr;
        points0_ = P_.points;

        // Work split: by Schur entry count for the dense assembly (a track's
        // contribution is quadratic in its length, so observation counts alone
        // balance it badly), by observation count for the per-camera CG passes.
        std::vector<uint64_t> ew(nImg_ + 1, 0), ow(nImg_ + 1, 0);
        for (uint32_t a = 0; a < nImg_; a++) {
            uint64_t e = 0;
            for (uint32_t t = P_.cam_obs_ranges[a]; t < P_.cam_obs_ranges[a + 1]; t++) {
                const uint32_t o = P_.cam_obs[t];
                e += o - P_.obs_ranges[P_.obs_point[o]] + 1;
            }
            ew[a + 1] = ew[a] + e;
            ow[a + 1] = ow[a] + (P_.cam_obs_ranges[a + 1] - P_.cam_obs_ranges[a]);
        }
        splitByWeight(ew, taskCount((int64_t)ew[nImg_], 1 << 14, nthreads_), asmSplit_);
        splitByWeight(ow, taskCount((int64_t)ow[nImg_], 1 << 13, nthreads_), cgSplit_);
        // A task owns whole frames: the rows of a frame's pose are written by
        // every image in it, so a split inside one would race.
        snapToFrames(asmSplit_);
        snapToFrames(cgSplit_);
        const int nAsm = (int)asmSplit_.size() - 1, nCg = (int)cgSplit_.size() - 1;
        // Points come in id order, which bunches the long old tracks: equal point
        // counts gave one task 2.6x the mean observations (F-PI, 16 threads).
        const int nPt = taskCount(nPts_, 2048, nthreads_);
        splitByWeight(P_.obs_ranges, nPt > 1 ? 8 * nPt : 1, ptSplit_);

        if (!useCG_ || haveFallback_) {
            S_.init(n_);
            if (m_) {
                sbuf_.assign((size_t)nAsm * m_ * n_, 0.0);
                sgbuf_.assign((size_t)nAsm * m_, 0.0);
            }
        }
        camRows_.reset();
        camRows32_.reset();
        if (useCG_) {
            cgR_.assign(n_, 0.0);
            cgZ_.assign(n_, 0.0);
            cgP_.assign(n_, 0.0);
            cgSp_.assign(n_, 0.0);
            cgV_.assign(3 * (size_t)nPts_, 0.0);
            cgB_.assign((size_t)kCamBlk * nImg_, 0.0);
            cgM_.assign((size_t)kCamBlk * P_.num_prec_blocks, 0.0);
            if (!exclusive_) {
                cgGIntr_.assign((size_t)nCg * tail_, 0.0);
                cgSpIntr_.assign((size_t)nCg * tail_, 0.0);
                cgGrp_.assign((size_t)nCg * nSharedBlk_ * kCamBlk, 0.0);
            }
            camRowOff_.assign(nImg_ + 1, 0);
            for (uint32_t a = 0; a < nImg_; a++)
                camRowOff_[a + 1] = camRowOff_[a] + (uint64_t)(2 * dof_[a] + 6) *
                                                        (P_.cam_obs_ranges[a + 1] - P_.cam_obs_ranges[a]);
            // jacobianPass() fills every row before CG reads it.
            if (camCache_ && jac32_) camRows32_.reset(new (std::nothrow) float[camRowOff_[nImg_]]);
            else if (camCache_) camRows_.reset(new (std::nothrow) double[camRowOff_[nImg_]]);
            if (camCached()) {
                camPoint_.resize(nObs_);
                camPos_.resize(nObs_);
                for (uint32_t t = 0; t < nObs_; t++) {
                    camPoint_[t] = P_.obs_point[P_.cam_obs[t]];
                    camPos_[P_.cam_obs[t]] = t;
                }
            }
        }
    }

    double allocatedMB() const {
        size_t b = (Jc_.capacity() + Jp_.capacity() + res_.capacity() + App_.capacity() +
                    W_.capacity() + Bp_.capacity() + Bp0_.capacity() + g_.capacity() +
                    poses0_.capacity() + exts0_.capacity() + intr0_.capacity() +
                    points0_.capacity() +
                    sbuf_.capacity() + sgbuf_.capacity() + cgR_.capacity() + cgZ_.capacity() +
                    cgP_.capacity() + cgSp_.capacity() + cgV_.capacity() + cgB_.capacity() +
                    cgM_.capacity() + cgGIntr_.capacity() + cgSpIntr_.capacity() +
                    cgGrp_.capacity() + camRowOff_.capacity()) *
                   8;
        b += tcA_.bytes() + (tcP_.capacity() + tcY_.capacity()) * 8 +
             (tcEnt_.capacity() + tcKey_.capacity() + tcRun_.capacity() + Jc32_.capacity() +
              Jp32_.capacity() + camPoint_.capacity() + camPos_.capacity()) * 4;
        if (camCached()) b += camRowOff_.back() * (camRows_ ? sizeof(double) : sizeof(float));
        if (tcG_) b += 21 * tcRun_.size() * sizeof(double);
        b += S_.bytes() + (P_.cam_obs.capacity() + P_.cam_obs_ranges.capacity() +
                           P_.cam_chunks.capacity() + P_.prec_blocks.capacity()) * 4;
        b += cols_.capacity() * sizeof(cols_[0]);
        return (double)b / (1024.0 * 1024.0);
    }

    template <class T>
    static void splitByWeight(const std::vector<T>& pre, int ntasks, std::vector<uint32_t>& out) {
        const uint32_t n = (uint32_t)pre.size() - 1;
        out.assign(1, 0);
        for (int t = 1; t < ntasks; t++) {
            const uint64_t target = pre[n] * (uint64_t)t / (uint64_t)ntasks;
            uint32_t i = (uint32_t)(std::lower_bound(pre.begin(), pre.end(), target) - pre.begin());
            out.push_back(std::max(i, out.back()));
        }
        out.push_back(n);
        for (size_t i = 1; i < out.size(); i++) out[i] = std::max(out[i], out[i - 1]);
    }

    // Move each boundary of an image split up to the start of its frame.
    void snapToFrames(std::vector<uint32_t>& split) const {
        if (!P_.hasRigs()) return;
        for (size_t k = 1; k + 1 < split.size(); k++) {
            uint32_t i = split[k];
            while (i > 0 && i < nImg_ && frame_[i - 1] == frame_[i]) i--;
            split[k] = std::max(i, split[k - 1]);
        }
    }

    // ================
    // one LM iteration
    // ================

    double iterate(double damping, bool reuse, bool cg) {
        auto mark = std::chrono::steady_clock::now();
        auto lap = [&mark] {
            const auto now = std::chrono::steady_clock::now();
            const double dt = std::chrono::duration<double>(now - mark).count();
            mark = now;
            return dt;
        };
        auto tj = Clock::now();
        if (reuse) {
            Bp_ = Bp0_;  // the point back-substitution overwrote it in place
            prof_.jbackup += lapSince(tj);
        } else {
            poses0_ = P_.poses;
            exts0_ = P_.exts;
            intr0_ = P_.intr;
            points0_ = P_.points;
            prof_.jbackup += lapSince(tj);
            jacobianPass();
            tj = Clock::now();
            Bp0_ = Bp_;
            prof_.jbackup += lapSince(tj);
            prof_.passes++;
        }
        if (hasPriors_) prior_.assemble(P_, P_.poses.data(), P_.exts.data(), damping, opt_.fix_rotations);
        prof_.jprior += lapSince(tj);
        if (!reuse && opt_.gradient_tol > 0 && gradientConverged()) return 0;
        prof_.jac += lap();
        pointPrep(damping);
        prof_.prep += lap();
        if (cg) {
            auto tc = Clock::now();
            cgCamDiag(damping);
            prof_.cdiag += lapSince(tc);
            if (hasPriors_) addPriorCg();
            addIntrinsicsTerms(damping, true);
            prof_.cprior += lapSince(tc);
            cgPrecFactor();
            prof_.cpfac += lapSince(tc);
            if (tcBuild_) coarseBuild();
            prof_.schur += lap();
            cgIters_ = runPCG(cgMaxit_);
        } else {
            schurAssemble(damping);
            prof_.schur += lap();
            auto t = Clock::now();
            if (hasPriors_) addPriorDense();
            addIntrinsicsTerms(damping, false);
            prof_.dprior += lapSince(t);
            S_.factor(*pool_, nthreads_);
            prof_.dfactor += lapSince(t);
            S_.solve(g_.data(), *pool_, nthreads_);
            prof_.dtri += lapSince(t);
            prof_.dsolves++;
        }
        prof_.lin += lap();
        dpAccum();
        pointUpdate();
        camUpdate();
        prof_.back += lap();
        const double c = computeCost();
        prof_.cost += lap();
        return c;
    }

    // Ceres' gradient test at the point the Jacobian pass has just evaluated,
    // before any Schur reduction: every column and point, priors included.
    bool gradientConverged() {
        gfull_.assign(n_, 0.0);
        for (uint32_t a = 0; a < nImg_; a++) {
            const uint32_t* cols = cols_[a].data();
            const uint32_t dof = dof_[a];
            for (uint32_t t = P_.cam_obs_ranges[a]; t < P_.cam_obs_ranges[a + 1]; t++) {
                const uint32_t o = P_.cam_obs[t];
                double J_b[2 * kMaxCamDof];
                const double* J = jcRow(o, J_b);
                const double r0 = res_[2 * (size_t)o], r1 = res_[2 * (size_t)o + 1];
                for (uint32_t r = 0; r < dof; r++) {
                    const double v = J[r] * r0 + J[dof + r] * r1;
                    if (std::isfinite(v)) gfull_[cols[r]] += v;
                }
            }
        }
        if (hasPriors_)
            for (uint32_t i = 0; i < poseDim_; i++) gfull_[i] += prior_.gradient()[i];
        for (const auto& p : P_.intrinsics_priors) {
            const auto& group = P_.groups[p.group];
            addIntrinsicsGradient(p, group, gfull_.data());
        }
        gptMax_ = 0;
        for (double v : Bp_) gptMax_ = std::max(gptMax_, std::isfinite(v) ? std::fabs(v) : INFINITY);
        const double gn = sfm::gradientNormParts(P_, P_.poses.data(), P_.exts.data(), gfull_.data(),
                                                 gptMax_, opt_.metres_per_unit).max();
        stats_.gradient_norms.push_back(gn);
        stats_.gradient_stop = gn <= opt_.gradient_tol;
        return stats_.gradient_stop;
    }

    void restore() {
        P_.poses = poses0_;
        P_.exts = exts0_;
        P_.intr = intr0_;
        P_.points = points0_;
    }

    // Jc, Jp, the weighted residual and the per-point normal blocks, and with CG
    // the same rows in camera order for the scatter pass. One task per range of
    // points, so App/Bp need no atomics (observations are stored point-major).
    void jacobianPass() {
        auto tp = Clock::now();
        frameRot_.resize(P_.num_frames);
        for (uint32_t f = 0; f < P_.num_frames; f++) axisTable(&P_.poses[6 * (size_t)f], frameRot_[f]);
        memberRot_.resize(P_.members.size());
        for (size_t m = 0; m < P_.members.size(); m++)
            axisTable(&P_.exts[P_.members[m].ext_offset], memberRot_[m]);
        withLoss(opt_.loss, [&](auto L) {
            using LT = decltype(L);
            const int nt = (int)ptSplit_.size() - 1;
            const bool camOrder = camCached();
            taskSec_.assign(nt, 0.0);
            pool_->run(nt, nthreads_, [&](int t, int) {
                auto t0 = Clock::now();
                const uint32_t lo = ptSplit_[t], hi = ptSplit_[t + 1];
                double jcf[2 * kMaxCamDof], jpf[6], r[2], jcl[2 * kMaxCamDof], jpl[6];
                for (int64_t p = lo; p < hi; p++) {
                    double App[9] = {}, Bp[3] = {};
                    for (uint32_t o = P_.obs_ranges[p]; o < P_.obs_ranges[p + 1]; o++) {
                        const uint32_t img = P_.obs_image[o];
                        const uint32_t dofw = dof_[img], ne = efree_[img], gz = gz_[img];
                        const uint32_t emask = emask_[img];
                        double* jc = jac32_ ? jcl : &Jc_[P_.jc_off[o]];
                        double* jp = jac32_ ? jpl : &Jp_[6 * (size_t)o];
                        const uint32_t f = frame_[img];
                        const double* pose = &P_.poses[6 * (size_t)f];
                        withModel(model_[img], [&](auto M) {
                            using MT = decltype(M);
                            // The evaluated block is [6 | NE | kNumIntr]; the
                            // stored one [6 | ne | gz] (sfm/ba/Problem.h).
                            const bool rig = eoff_[img] != kNoSlot;
                            const int NE = rig ? 6 : 0;
                            const int DOF = 6 + NE + MT::kNumIntr;
                            if (rig)
                                jacobianRig<MT>(frameRot_[f], pose + 3, memberRot_[P_.image_member[img]],
                                                &P_.exts[eoff_[img] + 3], &P_.intr[ioff_[img]],
                                                &P_.points[3 * (size_t)p], &P_.obs_xy[2 * (size_t)o],
                                                r, jcf, jpf);
                            else
                                jacobian<MT>(frameRot_[f], pose + 3, &P_.intr[ioff_[img]],
                                             &P_.points[3 * (size_t)p], &P_.obs_xy[2 * (size_t)o], r, jcf,
                                             jpf);
                            const double sw =
                                std::sqrt(LT::weight(r[0] * r[0] + r[1] * r[1], lossParam_));
                            for (int row = 0; row < 2; row++) {
                                const double* src = jcf + row * DOF;
                                double* dst = jc + row * dofw;
                                for (uint32_t a = 0; a < 6; a++)
                                    dst[a] = opt_.fix_rotations && a < 3 ? 0 : src[a] * sw;
                                for (uint32_t i = 0, k = 6; i < 6; i++)
                                    if ((emask >> i) & 1u) dst[k++] = src[6 + i] * sw;
                                for (uint32_t i = 0; i < gz; i++)
                                    dst[6 + ne + i] = src[6 + NE + i] * sw;
                                for (int j = 0; j < 3; j++) jp[row * 3 + j] = jpf[row * 3 + j] * sw;
                            }
                            r[0] *= sw;
                            r[1] *= sw;
                        });
                        if (jac32_) {  // rounded before the point blocks see them
                            float* fc = &Jc32_[P_.jc_off[o]];
                            float* fp = &Jp32_[6 * (size_t)o];
                            for (uint32_t k = 0; k < 2 * dofw; k++) jc[k] = fc[k] = (float)jc[k];
                            for (int k = 0; k < 6; k++) jp[k] = fp[k] = (float)jp[k];
                        }
                        res_[2 * (size_t)o] = r[0];
                        res_[2 * (size_t)o + 1] = r[1];
                        if (camOrder) {
                            const uint32_t w = 2 * dofw;
                            const uint64_t d = camRowOff_[img] + (uint64_t)(w + 6) *
                                                                     (camPos_[o] - P_.cam_obs_ranges[img]);
                            if (jac32_) {
                                std::memcpy(&camRows32_[d], &Jc32_[P_.jc_off[o]], w * sizeof(float));
                                std::memcpy(&camRows32_[d + w], &Jp32_[6 * (size_t)o], 6 * sizeof(float));
                            } else {
                                std::memcpy(&camRows_[d], jc, w * sizeof(double));
                                std::memcpy(&camRows_[d + w], jp, 6 * sizeof(double));
                            }
                        }
                        for (int i = 0; i < 3; i++) {
                            for (int j = 0; j < 3; j++) {
                                const double v = jp[i] * jp[j] + jp[3 + i] * jp[3 + j];
                                if (std::isfinite(v)) App[3 * i + j] += v;
                            }
                            const double bv = jp[i] * r[0] + jp[3 + i] * r[1];
                            if (std::isfinite(bv)) Bp[i] += bv;
                        }
                    }
                    memcpy(&App_[9 * (size_t)p], App, sizeof App);
                    memcpy(&Bp_[3 * (size_t)p], Bp, sizeof Bp);
                }
                taskSec_[t] = lapSince(t0);
            });
        });
        prof_.jpass += lapSince(tp);
        addTaskTimes(prof_.jtaskMax, prof_.jtaskSum, prof_.jtasks);
    }

    // W = (App + lambda)^-1, by the adjugate formula of common/linalg.slang.
    void pointPrep(double lambda) {
        const double d = 1.0 + lambda;
        const int nt = taskCount(nPts_, 4096, nthreads_);
        pool_->run(nt, nthreads_, [&](int t, int) {
            int64_t lo, hi;
            taskRange(nPts_, nt, t, lo, hi);
            for (int64_t p = lo; p < hi; p++) {
                double m[9];
                memcpy(m, &App_[9 * (size_t)p], sizeof m);
                m[0] *= d;
                m[4] *= d;
                m[8] *= d;
                const double c00 = m[4] * m[8] - m[5] * m[7];
                const double c01 = m[5] * m[6] - m[3] * m[8];
                const double c02 = m[3] * m[7] - m[4] * m[6];
                const double inv = 1.0 / (m[0] * c00 + m[1] * c01 + m[2] * c02);
                double* w = &W_[9 * (size_t)p];
                w[0] = c00 * inv;
                w[1] = (m[2] * m[7] - m[1] * m[8]) * inv;
                w[2] = (m[1] * m[5] - m[2] * m[4]) * inv;
                w[3] = c01 * inv;
                w[4] = (m[0] * m[8] - m[2] * m[6]) * inv;
                w[5] = (m[2] * m[3] - m[0] * m[5]) * inv;
                w[6] = c02 * inv;
                w[7] = (m[1] * m[6] - m[0] * m[7]) * inv;
                w[8] = (m[0] * m[4] - m[1] * m[3]) * inv;
            }
        });
    }

    // ================
    // dense path
    // ================

    int sharedSlot(uint32_t col) const {
        return col >= poseDim_ ? srow_[col - poseDim_] : -1;
    }

    // Multiple tasks can touch an exclusive row through a shared column.
    // Buffer those lower entries in the shared column's unused mirrored slots.
    void addAt(uint32_t r, uint32_t c, double v, double* sb) {
        const int k = sharedSlot(r);
        if (k >= 0) sb[(size_t)c * m_ + k] += v;
        else if (const int j = sharedSlot(c); j >= 0) sb[(size_t)r * m_ + j] += v;
        else S_.row(r)[c] += v;
    }

    static void schurSpan(double* dst, const double* j0, const double* j1, uint32_t count,
                          double z0, double z1) {
        uint32_t c = 0;
#if defined(__SSE2__) || defined(_M_X64)
        const __m128d x = _mm_set1_pd(z0), y = _mm_set1_pd(z1), sign = _mm_set1_pd(-0.0);
        const __m128i exp = _mm_set_epi32(0x7ff00000, 0, 0x7ff00000, 0);
        for (; c + 1 < count; c += 2) {
            const __m128d v = _mm_xor_pd(sign, _mm_add_pd(_mm_mul_pd(x, _mm_loadu_pd(j0 + c)),
                                                         _mm_mul_pd(y, _mm_loadu_pd(j1 + c))));
            const __m128i e = _mm_cmpeq_epi32(_mm_and_si128(_mm_castpd_si128(v), exp), exp);
            const int bad = _mm_movemask_pd(_mm_castsi128_pd(e));
            if (!bad) {
                _mm_storeu_pd(dst + c, _mm_add_pd(_mm_loadu_pd(dst + c), v));
            } else {
                if (!(bad & 1)) dst[c] += _mm_cvtsd_f64(v);
                if (!(bad & 2)) dst[c + 1] += _mm_cvtsd_f64(_mm_unpackhi_pd(v, v));
            }
        }
#endif
        for (; c < count; c++) {
            const double v = -(z0 * j0[c] + z1 * j1[c]);
            if (std::isfinite(v)) dst[c] += v;
        }
    }

    void schurPair(const uint32_t* colsA, const uint32_t* colsB, const uint32_t aEnd[4],
                   const uint32_t bEnd[4], const double* z0, const double* z1,
                   const double* Jcj, double* sb) {
        const double* j1 = Jcj + bEnd[3];
        const bool differentFrame = colsA[0] != colsB[0];
        if (differentFrame)
            for (uint32_t r = 0; r < 6; r++)
                schurSpan(S_.row(colsA[0] + r) + colsB[0], Jcj, j1, 6, z0[r], z1[r]);
        // Pose, extrinsic and intrinsics spans are contiguous and either coincide
        // or are disjoint. Keep A spans in order for the mirrored destinations.
        for (int ai = 0; ai < 3; ai++) {
            const uint32_t a = aEnd[ai], na = aEnd[ai + 1] - a;
            if (!na) continue;
            const uint32_t R = colsA[a];
            const int ar = sharedSlot(R);
            for (int bi = differentFrame && ai == 0 ? 1 : 0; bi < 3; bi++) {
                const uint32_t b = bEnd[bi], nb = bEnd[bi + 1] - b;
                if (!nb) continue;
                const uint32_t C = colsB[b];
                const bool same = R == C;
                if (R <= C) {
                    const int br = sharedSlot(C);
                    if (br >= 0) {
                        for (uint32_t r = 0; r < na; r++) {
                            const uint32_t lo = same ? r + 1 : 0;
                            if (lo < nb)
                                schurSpan(sb + (size_t)(R + r) * m_ + br + lo,
                                          Jcj + b + lo, j1 + b + lo, nb - lo, z0[a + r], z1[a + r]);
                        }
                    } else if (ar >= 0) {
                        for (uint32_t c = 0; c < nb; c++)
                            schurSpan(sb + (size_t)(C + c) * m_ + ar, z0 + a, z1 + a, na,
                                      Jcj[b + c], j1[b + c]);
                    } else {
                        for (uint32_t c = 0; c < nb; c++)
                            schurSpan(S_.row(C + c) + R, z0 + a, z1 + a, same ? c : na,
                                      Jcj[b + c], j1[b + c]);
                    }
                    if (!same) continue;
                    // The upper contribution to a folded entry precedes its lower one.
                    for (uint32_t r = 0; r < na; r++) {
                        const double v = -(z0[a + r] * Jcj[b + r] + z1[a + r] * j1[b + r]);
                        if (std::isfinite(v)) addAt(R + r, R + r, v + v, sb);
                    }
                }
                if (ar >= 0) {
                    for (uint32_t c = 0; c < nb; c++) {
                        const uint32_t lo = same ? c + 1 : 0;
                        if (lo < na)
                            schurSpan(sb + (size_t)(C + c) * m_ + ar + lo,
                                      z0 + a + lo, z1 + a + lo, na - lo, Jcj[b + c], j1[b + c]);
                    }
                } else if (const int br = sharedSlot(C); br >= 0) {
                    for (uint32_t r = 0; r < na; r++)
                        schurSpan(sb + (size_t)(R + r) * m_ + br, Jcj + b, j1 + b, nb,
                                  z0[a + r], z1[a + r]);
                } else {
                    for (uint32_t r = 0; r < na; r++)
                        schurSpan(S_.row(R + r) + C, Jcj + b, j1 + b, same ? r : nb,
                                  z0[a + r], z1[a + r]);
                }
            }
        }
    }
    void addG(uint32_t col, double v, double* sg) {
        if (col >= poseDim_) {
            const int k = srow_[col - poseDim_];
            if (k >= 0) {
                sg[k] += v;
                return;
            }
        }
        g_[col] += v;
    }

    void schurAssemble(double lambda) {
        auto ts = Clock::now();
        S_.zero(*pool_, nthreads_);
        std::fill(g_.begin(), g_.end(), 0.0);
        if (m_) {
            std::fill(sbuf_.begin(), sbuf_.end(), 0.0);
            std::fill(sgbuf_.begin(), sgbuf_.end(), 0.0);
        }
        const double dmp = 1.0 + lambda;
        const int nt = (int)asmSplit_.size() - 1;
        taskSec_.assign(nt, 0.0);
        taskPairs_.assign(nt, 0);
        prof_.szero += lapSince(ts);
        pool_->run(nt, nthreads_, [&](int task, int) {
            auto t0 = Clock::now();
            uint64_t pairs = 0;
            double* sb = m_ ? &sbuf_[(size_t)task * m_ * n_] : nullptr;
            double* sg = m_ ? &sgbuf_[(size_t)task * m_] : nullptr;
            double z0[kMaxCamDof], z1[kMaxCamDof];
            for (uint32_t a = asmSplit_[task]; a < asmSplit_[task + 1]; a++) {
                const uint32_t* colsA = cols_[a].data();
                const uint32_t dofi = dof_[a];
                const uint32_t aEnd[4] = {0, 6, 6u + efree_[a], dofi};
                for (uint32_t t = P_.cam_obs_ranges[a]; t < P_.cam_obs_ranges[a + 1]; t++) {
                    const uint32_t oi = P_.cam_obs[t];
                    const uint32_t p = P_.obs_point[oi];
                    pairs += oi - P_.obs_ranges[p];
                    const double* Wp = &W_[9 * (size_t)p];
                    double Jpi_b[6];
                    const double* Jpi = jpRow(oi, Jpi_b);
                    double Jci_b[2 * kMaxCamDof];
                    const double* Jci = jcRow(oi, Jci_b);
                    double Y[6];
                    for (int row = 0; row < 2; row++)
                        for (int j = 0; j < 3; j++)
                            Y[3 * row + j] = Jpi[3 * row] * Wp[j] + Jpi[3 * row + 1] * Wp[3 + j] +
                                             Jpi[3 * row + 2] * Wp[6 + j];
                    for (uint32_t oj = P_.obs_ranges[p]; oj <= oi; oj++) {
                        double Jpj_b[6];
                        const double* Jpj = jpRow(oj, Jpj_b);
                        const double q00 = Y[0] * Jpj[0] + Y[1] * Jpj[1] + Y[2] * Jpj[2];
                        const double q01 = Y[0] * Jpj[3] + Y[1] * Jpj[4] + Y[2] * Jpj[5];
                        const double q10 = Y[3] * Jpj[0] + Y[4] * Jpj[1] + Y[5] * Jpj[2];
                        const double q11 = Y[3] * Jpj[3] + Y[4] * Jpj[4] + Y[5] * Jpj[5];
                        for (uint32_t r = 0; r < dofi; r++) {
                            z0[r] = Jci[r] * q00 + Jci[dofi + r] * q10;
                            z1[r] = Jci[r] * q01 + Jci[dofi + r] * q11;
                        }
                        if (oj == oi) {
                            const double* Bp = &Bp_[3 * (size_t)p];
                            const double yb0 = Y[0] * Bp[0] + Y[1] * Bp[1] + Y[2] * Bp[2];
                            const double yb1 = Y[3] * Bp[0] + Y[4] * Bp[1] + Y[5] * Bp[2];
                            const double r0 = res_[2 * (size_t)oi] - yb0;
                            const double r1 = res_[2 * (size_t)oi + 1] - yb1;
                            for (uint32_t r = 0; r < dofi; r++) {
                                const double gv = Jci[r] * r0 + Jci[dofi + r] * r1;
                                if (std::isfinite(gv)) addG(colsA[r], gv, sg);
                                for (uint32_t c = 0; c <= r; c++) {
                                    double jj = Jci[r] * Jci[c] + Jci[dofi + r] * Jci[dofi + c];
                                    if (r == c) jj *= dmp;
                                    const double v =
                                        jj - (z0[r] * Jci[c] + z1[r] * Jci[dofi + c]);
                                    if (std::isfinite(v)) addAt(colsA[r], colsA[c], v, sb);
                                }
                            }
                            continue;
                        }
                        const uint32_t b = P_.obs_image[oj];
                        double Jcj_b[2 * kMaxCamDof];
                        const double* Jcj = jcRow(oj, Jcj_b);
                        const uint32_t bEnd[4] = {0, 6, 6u + efree_[b], dof_[b]};
                        schurPair(colsA, cols_[b].data(), aEnd, bEnd, z0, z1, Jcj, sb);
                    }
                }
            }
            taskPairs_[task] = pairs;
            taskSec_[task] = lapSince(t0);
        });
        prof_.spair += lapSince(ts);
        addTaskTimes(prof_.staskMax, prof_.staskSum, prof_.stasks);
        for (uint64_t c : taskPairs_) prof_.pairs += c;
        prof_.asms++;
        if (!m_) return;
        const int nt2 = taskCount(n_, 4096, nthreads_);
        pool_->run(nt2, nthreads_, [&](int t, int) {
            int64_t lo, hi;
            taskRange(n_, nt2, t, lo, hi);
            const int64_t exclusiveHi = std::min<int64_t>(hi, exclusiveEnd_);
            for (uint32_t k = 0; k < m_; k++) {
                const uint32_t R = sharedCol_[k];
                double* Srow = S_.row(R);
                const auto sumSlot = [&](int64_t c) {
                    double s = 0;
                    for (int q = 0; q < nt; q++)
                        s += sbuf_[(size_t)q * m_ * n_ + (size_t)c * m_ + k];
                    return s;
                };
                for (int64_t c = lo; c < hi && c <= (int64_t)R; c++) Srow[c] += sumSlot(c);
                for (int64_t r = std::max(lo, (int64_t)R + 1); r < exclusiveHi; r++)
                    if (sharedSlot((uint32_t)r) < 0) S_.row((uint32_t)r)[R] += sumSlot(r);
            }
        });
        for (uint32_t k = 0; k < m_; k++) {
            double s = 0;
            for (int q = 0; q < nt; q++) s += sgbuf_[(size_t)q * m_ + k];
            g_[sharedCol_[k]] += s;
        }
        prof_.sfold += lapSince(ts);
    }

    // ================
    // priors (sfm/ba/Priors.h): the assembled frame blocks into whichever
    // system this iteration builds
    // ================

    double intrinsicsPriorCost() const {
        double cost = 0;
        for (const auto& p : P_.intrinsics_priors) {
            const double* x = &P_.intr[P_.groups[p.group].intr_offset + p.first];
            for (uint32_t a = 0; a < p.count; ++a) {
                const double da = x[a] - p.reference[a];
                cost += 0.5 * p.precision[pidx(a, a)] * da * da;
                for (uint32_t b = 0; b < a; ++b)
                    cost += p.precision[pidx(a, b)] * da * (x[b] - p.reference[b]);
            }
        }
        return cost;
    }

    void addIntrinsicsGradient(const BAProblem::IntrinsicsPrior& p, const BAProblem::Group& group,
                               double* gradient) const {
        const double* x = &P_.intr[group.intr_offset + p.first];
        double* g = gradient + group.intr_col + p.first;
        for (uint32_t a = 0; a < p.count; ++a) {
            const double da = x[a] - p.reference[a];
            g[a] += p.precision[pidx(a, a)] * da;
            for (uint32_t b = 0; b < a; ++b) {
                const double h = p.precision[pidx(a, b)];
                g[a] += h * (x[b] - p.reference[b]);
                g[b] += h * da;
            }
        }
    }

    void addIntrinsicsTerms(double damping, bool cg) {
        for (const auto& p : P_.intrinsics_priors) {
            const auto& group = P_.groups[p.group];
            const uint32_t col = group.intr_col + p.first;
            addIntrinsicsGradient(p, group, g_.data());
            if (cg) {
                // B participates in the implicit product; add the factor only once per group.
                const uint32_t img = priorImage_[p.group];
                const uint32_t off = 6 + efree_[img] + p.first;
                const uint32_t block = exclusive_ ? img : P_.num_frames +
                    (uint32_t)P_.members.size() + p.group;
                double* B = &cgB_[(size_t)kCamBlk * img];
                double* M = &cgM_[(size_t)kCamBlk * block];
                const uint32_t moff = exclusive_ ? off : p.first;
                for (uint32_t a = 0; a < p.count; ++a)
                    for (uint32_t b = 0; b <= a; ++b) {
                        const double h = p.precision[pidx(a, b)] * (a == b ? 1 + damping : 1);
                        B[pidx(off + a, off + b)] += h;
                        M[pidx(moff + a, moff + b)] += h;
                    }
            } else {
                for (uint32_t a = 0; a < p.count; ++a)
                    for (uint32_t b = 0; b <= a; ++b)
                        S_.row(col + a)[col + b] += p.precision[pidx(a, b)] * (a == b ? 1 + damping : 1);
            }
        }
    }

    void addPriorDense() {
        const std::vector<uint32_t>& cols = prior_.cols();
        const std::vector<uint32_t>& erow = prior_.entryRow();
        const std::vector<double>& blk = prior_.blocks();
        for (uint32_t e = 0; e < cols.size(); e++) {
            const uint32_t r = erow[e], c = cols[e];
            if (r < c) continue;
            for (uint32_t a = 0; a < 6; a++)
                for (uint32_t b = 0; b < 6; b++) {
                    if (r == c && b > a) continue;
                    S_.row(6 * r + a)[6 * c + b] += blk[36 * (size_t)e + 6 * a + b];
                }
        }
        const std::vector<double>& g = prior_.gradient();
        for (uint32_t i = 0; i < poseDim_; i++) g_[i] += g[i];
    }

    // Diagonal blocks into the preconditioner (frame f's block is block f on
    // either partition, pose rows first) and the gradient.
    void addPriorCg() {
        const std::vector<uint32_t>& cols = prior_.cols();
        const std::vector<uint32_t>& erow = prior_.entryRow();
        const std::vector<double>& blk = prior_.blocks();
        for (uint32_t e = 0; e < cols.size(); e++) {
            const uint32_t r = erow[e];
            if (cols[e] != r) continue;
            double* M = &cgM_[(size_t)kCamBlk * r];
            for (uint32_t a = 0; a < 6; a++)
                for (uint32_t b = 0; b <= a; b++) M[pidx(a, b)] += blk[36 * (size_t)e + 6 * a + b];
        }
        const std::vector<double>& g = prior_.gradient();
        for (uint32_t i = 0; i < poseDim_; i++) g_[i] += g[i];
    }

    void priorMatvec() {
        const std::vector<uint32_t>& rows = prior_.rows();
        const std::vector<uint32_t>& cols = prior_.cols();
        const std::vector<double>& blk = prior_.blocks();
        const uint32_t nf = P_.num_frames;
        const int nt = taskCount(nf, 256, nthreads_);
        pool_->run(nt, nthreads_, [&](int t, int) {
            int64_t lo, hi;
            taskRange(nf, nt, t, lo, hi);
            for (int64_t f = lo; f < hi; f++) {
                double acc[6] = {0, 0, 0, 0, 0, 0};
                for (uint32_t e = rows[f]; e < rows[f + 1]; e++) {
                    const double* B = &blk[36 * (size_t)e];
                    const double* x = &cgP_[6 * (size_t)cols[e]];
                    for (int a = 0; a < 6; a++)
                        for (int b = 0; b < 6; b++) acc[a] += B[6 * a + b] * x[b];
                }
                for (int a = 0; a < 6; a++) cgSp_[6 * (size_t)f + a] += acc[a];
            }
        });
    }

    // ================
    // implicit-Schur PCG
    // ================

    // B_c, the diagonal blocks of S under the preconditioner partition, and the
    // reduced right-hand side -- the diagonal-pair part of the dense assembly,
    // per camera (see cg_cam_diag in sfm/shaders/ba/cg.slang).
    void cgCamDiag(double lambda) {
        std::fill(cgB_.begin(), cgB_.end(), 0.0);
        std::fill(cgM_.begin(), cgM_.end(), 0.0);
        std::fill(g_.begin(), g_.end(), 0.0);
        if (!exclusive_) {
            std::fill(cgGIntr_.begin(), cgGIntr_.end(), 0.0);
            std::fill(cgGrp_.begin(), cgGrp_.end(), 0.0);
        }
        const double dmp = 1.0 + lambda;
        const int nt = (int)cgSplit_.size() - 1;
        const uint32_t mbase = P_.num_frames;
        pool_->run(nt, nthreads_, [&](int task, int) {
            double* gi = exclusive_ ? nullptr : &cgGIntr_[(size_t)task * tail_];
            double* gb = exclusive_ ? nullptr : &cgGrp_[(size_t)task * nSharedBlk_ * kCamBlk];
            double accB[kCamBlk], accM[kCamBlk], gacc[kMaxCamDof], z0[kMaxCamDof], z1[kMaxCamDof];
            for (uint32_t img = cgSplit_[task]; img < cgSplit_[task + 1]; img++) {
                const uint32_t* cols = cols_[img].data();
                const uint32_t dof = dof_[img];
                const uint32_t nb = dof * (dof + 1) / 2;
                std::fill(accB, accB + nb, 0.0);
                std::fill(accM, accM + nb, 0.0);
                std::fill(gacc, gacc + dof, 0.0);
                uint64_t d = camRowOff_[img];
                for (uint32_t t = P_.cam_obs_ranges[img]; t < P_.cam_obs_ranges[img + 1];
                     t++, d += 2 * dof + 6) {
                    const uint32_t o = P_.cam_obs[t];
                    double row_b[2 * kMaxCamDof + 6];
                    const double *Jc, *Jp;
                    const uint32_t p = camObs(t, d, dof, row_b, Jc, Jp);
                    const double* Wp = &W_[9 * (size_t)p];
                    const double* Bp = &Bp_[3 * (size_t)p];
                    double Y[6];
                    for (int row = 0; row < 2; row++)
                        for (int j = 0; j < 3; j++)
                            Y[3 * row + j] = Jp[3 * row] * Wp[j] + Jp[3 * row + 1] * Wp[3 + j] +
                                             Jp[3 * row + 2] * Wp[6 + j];
                    const double q00 = Y[0] * Jp[0] + Y[1] * Jp[1] + Y[2] * Jp[2];
                    const double q01 = Y[0] * Jp[3] + Y[1] * Jp[4] + Y[2] * Jp[5];
                    const double q10 = Y[3] * Jp[0] + Y[4] * Jp[1] + Y[5] * Jp[2];
                    const double q11 = Y[3] * Jp[3] + Y[4] * Jp[4] + Y[5] * Jp[5];
                    for (uint32_t r = 0; r < dof; r++) {
                        z0[r] = Jc[r] * q00 + Jc[dof + r] * q10;
                        z1[r] = Jc[r] * q01 + Jc[dof + r] * q11;
                    }
                    for (uint32_t r = 0; r < dof; r++)
                        for (uint32_t c = 0; c <= r; c++) {
                            accM[pidx(r, c)] += z0[r] * Jc[c] + z1[r] * Jc[dof + c];
                            accB[pidx(r, c)] += Jc[r] * Jc[c] + Jc[dof + r] * Jc[dof + c];
                        }
                    const double yb0 = Y[0] * Bp[0] + Y[1] * Bp[1] + Y[2] * Bp[2];
                    const double yb1 = Y[3] * Bp[0] + Y[4] * Bp[1] + Y[5] * Bp[2];
                    const double d0 = yb0 - res_[2 * (size_t)o];
                    const double d1 = yb1 - res_[2 * (size_t)o + 1];
                    for (uint32_t r = 0; r < dof; r++)
                        gacc[r] += Jc[r] * d0 + Jc[dof + r] * d1;
                }
                double* Bblk = &cgB_[(size_t)kCamBlk * img];
                // M's rows go to the partition block owning them: the image's
                // (exclusive) or the frame's directly, this task's both; the
                // member's and group's through per-task slots summed afterwards.
                double* Fblk = exclusive_ ? &cgM_[(size_t)kCamBlk * img]
                                          : &cgM_[(size_t)kCamBlk * frame_[img]];
                double* Mblk = nullptr;
                double* Gblk = nullptr;
                const uint32_t ne = efree_[img];
                if (!exclusive_) {
                    if (ne) Mblk = gb + (size_t)(P_.image_member[img]) * kCamBlk;
                    Gblk = gb + (size_t)(P_.members.size() + P_.image_group[img]) * kCamBlk;
                }
                for (uint32_t r = 0; r < dof; r++)
                    for (uint32_t c = 0; c <= r; c++) {
                        double jj = accB[pidx(r, c)];
                        if (r == c) jj *= dmp;
                        const double mv = jj - accM[pidx(r, c)];
                        if (std::isfinite(jj)) Bblk[pidx(r, c)] += jj;
                        if (!std::isfinite(mv)) continue;
                        if (exclusive_ || r < 6) Fblk[pidx(r, c)] += mv;
                        else if (r < 6 + ne) { if (c >= 6) Mblk[pidx(r - 6, c - 6)] += mv; }
                        else if (c >= 6 + ne) Gblk[pidx(r - 6 - ne, c - 6 - ne)] += mv;
                    }
                for (uint32_t r = 0; r < dof; r++) {
                    if (!std::isfinite(gacc[r])) continue;
                    if (exclusive_ || cols[r] < poseDim_) g_[cols[r]] -= gacc[r];
                    else gi[cols[r] - poseDim_] -= gacc[r];
                }
            }
        });
        if (exclusive_) return;
        for (int q = 0; q < nt; q++) {
            const double* gq = &cgGIntr_[(size_t)q * tail_];
            for (uint32_t i = 0; i < tail_; i++) g_[poseDim_ + i] += gq[i];
        }
        for (uint32_t b = 0; b < nSharedBlk_; b++) {
            double* dst = &cgM_[(size_t)kCamBlk * (mbase + b)];
            for (int q = 0; q < nt; q++) {
                const double* src = &cgGrp_[((size_t)q * nSharedBlk_ + b) * kCamBlk];
                for (uint32_t i = 0; i < kCamBlk; i++) dst[i] += src[i];
            }
        }
    }

    void cgPrecFactor() {
        const uint32_t nblk = P_.num_prec_blocks;
        const int nt = taskCount(nblk, 256, nthreads_);
        pool_->run(nt, nthreads_, [&](int t, int) {
            int64_t lo, hi;
            taskRange(nblk, nt, t, lo, hi);
            for (int64_t b = lo; b < hi; b++) {
                const uint32_t dof = P_.prec_blocks[4 * b + 1] + P_.prec_blocks[4 * b + 3];
                if (!dof) continue;
                double* L = &cgM_[(size_t)kCamBlk * b];
                // as cg_prec_fact: a failed pivot is floored and decoupled
                double f = 1e-30;
                for (uint32_t j = 0; j < dof; j++)
                    if (L[pidx(j, j)] > f) f = L[pidx(j, j)];
                f = std::max(1e-10 * f, 1e-30);
                for (uint32_t j = 0; j < dof; j++) {
                    const bool ok = L[pidx(j, j)] > f;
                    const double d = std::sqrt(ok ? L[pidx(j, j)] : f);
                    L[pidx(j, j)] = d;
                    for (uint32_t i = j + 1; i < dof; i++) L[pidx(i, j)] = ok ? L[pidx(i, j)] / d : 0.0;
                    for (uint32_t c = j + 1; c < dof; c++)
                        for (uint32_t i = c; i < dof; i++)
                            L[pidx(i, c)] -= L[pidx(i, j)] * L[pidx(c, j)];
                }
            }
        });
    }

    uint32_t precCols(uint32_t b, uint32_t* cols) const {
        const uint32_t c0 = P_.prec_blocks[4 * b], l0 = P_.prec_blocks[4 * b + 1];
        const uint32_t c1 = P_.prec_blocks[4 * b + 2], l1 = P_.prec_blocks[4 * b + 3];
        for (uint32_t i = 0; i < l0; i++) cols[i] = c0 + i;
        for (uint32_t i = 0; i < l1; i++) cols[l0 + i] = c1 + i;
        return l0 + l1;
    }

    void cgPrecApply(const std::vector<double>& r, std::vector<double>& z) {
        auto tp = Clock::now();
        const uint32_t nblk = P_.num_prec_blocks;
        const int nt = taskCount(nblk, 256, nthreads_);
        pool_->run(nt, nthreads_, [&](int t, int) {
            int64_t lo, hi;
            taskRange(nblk, nt, t, lo, hi);
            uint32_t cols[kMaxCamDof];
            double y[kMaxCamDof];
            for (int64_t b = lo; b < hi; b++) {
                const uint32_t dof = precCols((uint32_t)b, cols);
                if (!dof) continue;
                const double* L = &cgM_[(size_t)kCamBlk * b];
                for (uint32_t i = 0; i < dof; i++) {
                    double v = r[cols[i]];
                    for (uint32_t j = 0; j < i; j++) v -= L[pidx(i, j)] * y[j];
                    y[i] = v / L[pidx(i, i)];
                }
                for (int i = (int)dof - 1; i >= 0; i--) {
                    double v = y[i];
                    for (uint32_t j = (uint32_t)i + 1; j < dof; j++)
                        v -= L[pidx(j, (uint32_t)i)] * y[j];
                    y[i] = v / L[pidx((uint32_t)i, (uint32_t)i)];
                }
                for (uint32_t i = 0; i < dof; i++) z[cols[i]] = y[i];
            }
        });
        prof_.prec += lapSince(tp);
        if (tcUse_) coarseApply(r, z);
        prof_.coarse += lapSince(tp);
    }

    // ================
    // coarse correction (README.md, "Coarse correction")
    // ================

    // P_f: pose deltas of a similarity motion (w, tau, s) of the world,
    // d(angle-axis) = -Jr^-1 w and dt = s t - R tau; 6x7 row-major per frame.
    void coarseBasis() {
        const uint32_t nf = P_.num_frames;
        const int nt = taskCount(nf, 1024, nthreads_);
        pool_->run(nt, nthreads_, [&](int task, int) {
            int64_t lo, hi;
            taskRange(nf, nt, task, lo, hi);
            for (int64_t f = lo; f < hi; f++) {
                const double* q = &P_.poses[6 * (size_t)f];
                double* B = &tcP_[42 * (size_t)f];
                std::fill(B, B + 42, 0.0);
                const double th2 = q[0] * q[0] + q[1] * q[1] + q[2] * q[2], th = std::sqrt(th2);
                const double K[9] = {0, -q[2], q[1], q[2], 0, -q[0], -q[1], q[0], 0};
                double K2[9];
                for (int i = 0; i < 3; i++)
                    for (int j = 0; j < 3; j++)
                        K2[3 * i + j] = K[3 * i] * K[j] + K[3 * i + 1] * K[3 + j] + K[3 * i + 2] * K[6 + j];
                const bool nearZero = th < 1e-3;
                const double s1 = nearZero ? 1.0 : std::sin(th) / th;
                const double c1 = nearZero ? 0.5 : (1 - std::cos(th)) / th2;
                const double c2 =
                    nearZero ? 1.0 / 12 : 1 / th2 - (1 + std::cos(th)) / (2 * th * std::sin(th));
                for (int i = 0; i < 3; i++) {
                    for (int j = 0; j < 3; j++) {
                        B[7 * i + j] = -((i == j) + 0.5 * K[3 * i + j] + c2 * K2[3 * i + j]);
                        B[7 * (3 + i) + 3 + j] = -((i == j) + s1 * K[3 * i + j] + c1 * K2[3 * i + j]);
                    }
                    B[7 * (3 + i) + 6] = q[3 + i];
                }
            }
        });
    }

    // G = sum over run r of P_f^T Jc_pose^T Jp.
    const double* runG(uint32_t r, double* G) const {
        uint32_t o = tcRun_[r];
        const uint32_t end = P_.obs_ranges[P_.obs_point[o] + 1];
        std::fill(G, G + 21, 0.0);
        const uint32_t c = frame_[P_.obs_image[o]] / tcK_;
        for (; o < end && frame_[P_.obs_image[o]] / tcK_ == c; o++) {
            const uint32_t img = P_.obs_image[o], dof = dof_[img];
            const double* Pf = &tcP_[42 * (size_t)frame_[img]];
            double Jc_b[2 * kMaxCamDof];
            const double* Jc = jcRow(o, Jc_b);
            double Jp_b[6];
            const double* Jp = jpRow(o, Jp_b);
            for (int i = 0; i < 7; i++) {
                double q0 = 0, q1 = 0;
                for (int a = 0; a < 6; a++) {
                    q0 += Pf[7 * a + i] * Jc[a];
                    q1 += Pf[7 * a + i] * Jc[dof + a];
                }
                for (int j = 0; j < 3; j++) G[3 * i + j] += q0 * Jp[j] + q1 * Jp[3 + j];
            }
        }
        return G;
    }

    // A_c = P^T S P, factored. A task owns a range of block rows, so every
    // write is its own: the B part from its frames' images, the Schur part
    // from the run pairs keyed to its rows.
    void coarseBuild() {
        auto tb = Clock::now();
        coarseBasis();
        prof_.cbasis += lapSince(tb);
        tcA_.zero(*pool_, nthreads_);
        if (tcG_) {
            const uint32_t nr = (uint32_t)tcRun_.size();
            const int ntr = taskCount(nr, 4096, nthreads_);
            pool_->run(ntr, nthreads_, [&](int t, int) {
                int64_t lo, hi;
                taskRange(nr, ntr, t, lo, hi);
                for (int64_t r = lo; r < hi; r++) runG((uint32_t)r, &tcG_[21 * (size_t)r]);
            });
        }
        const int nt = (int)tcSplit_.size() - 1;
        pool_->run(nt, nthreads_, [&](int task, int) {
            for (uint32_t c = tcSplit_[task]; c < tcSplit_[task + 1]; c++) {
                const uint32_t f1 = std::min(P_.num_frames, (c + 1) * tcK_);
                for (uint32_t img = frameImg_[c * tcK_]; img < frameImg_[f1]; img++) {
                    const double* Bb = &cgB_[(size_t)kCamBlk * img];
                    const double* Pf = &tcP_[42 * (size_t)frame_[img]];
                    double BP[42];
                    for (int r = 0; r < 6; r++)
                        for (int j = 0; j < 7; j++) {
                            double v = 0;
                            for (int l = 0; l < 6; l++)
                                v += Bb[r >= l ? pidx(r, l) : pidx(l, r)] * Pf[7 * l + j];
                            BP[7 * r + j] = v;
                        }
                    for (uint32_t i = 0; i < 7; i++) {
                        double* row = tcA_.row(7 * c + i) + 7 * c;
                        for (uint32_t j = 0; j <= i; j++) {
                            double v = 0;
                            for (int l = 0; l < 6; l++) v += Pf[7 * l + i] * BP[7 * l + j];
                            if (std::isfinite(v)) row[j] += v;
                        }
                    }
                }
                double GW[21], Gb[21];
                for (uint32_t cv = 0; cv <= c; cv++) {
                    const uint64_t key = (uint64_t)c * (c + 1) / 2 + cv;
                    for (uint32_t e = tcKey_[key]; e < tcKey_[key + 1]; e++) {
                        const uint32_t ru = tcEnt_[2 * (size_t)e], rv = tcEnt_[2 * (size_t)e + 1];
                        const double* W = &W_[9 * (size_t)P_.obs_point[tcRun_[ru]]];
                        const double* G = tcG_ ? &tcG_[21 * (size_t)ru] : runG(ru, Gb);
                        for (int i = 0; i < 7; i++)
                            for (int j = 0; j < 3; j++)
                                GW[3 * i + j] = G[3 * i] * W[j] + G[3 * i + 1] * W[3 + j] +
                                                G[3 * i + 2] * W[6 + j];
                        if (rv != ru) G = tcG_ ? &tcG_[21 * (size_t)rv] : runG(rv, Gb);
                        for (uint32_t i = 0; i < 7; i++) {
                            double* row = tcA_.row(7 * c + i) + 7 * cv;
                            for (uint32_t j = 0; j < 7 && 7 * cv + j <= 7 * c + i; j++) {
                                const double v = GW[3 * i] * G[3 * j] + GW[3 * i + 1] * G[3 * j + 1] +
                                                 GW[3 * i + 2] * G[3 * j + 2];
                                if (std::isfinite(v)) row[j] -= v;
                            }
                        }
                    }
                }
                // the global similarity is a gauge freedom: A_c is singular up
                // to the damping
                for (uint32_t i = 0; i < 7; i++) {
                    double& d = tcA_.row(7 * c + i)[7 * c + i];
                    tcDiag_[7 * c + i] = d;
                    d *= 1 + 1e-8;
                }
            }
        });
        prof_.casm += lapSince(tb);
        tcA_.factor(*pool_, nthreads_, tcDiag_.data(), 1e-6);
        prof_.cfac += lapSince(tb);
        prof_.cbuilds++;
        prof_.centries += tcEnt_.size() / 2;
    }

    void coarseApply(const std::vector<double>& r, std::vector<double>& z) {
        const uint32_t nf = P_.num_frames;
        std::fill(tcY_.begin(), tcY_.end(), 0.0);
        for (uint32_t f = 0; f < nf; f++) {
            const double* Pf = &tcP_[42 * (size_t)f];
            double* y = &tcY_[7 * (f / tcK_)];
            for (int j = 0; j < 7; j++) {
                double v = 0;
                for (int a = 0; a < 6; a++) v += Pf[7 * a + j] * r[6 * (size_t)f + a];
                y[j] += v;
            }
        }
        tcA_.solve(tcY_.data(), *pool_, nthreads_);
        for (uint32_t f = 0; f < nf; f++) {
            const double* Pf = &tcP_[42 * (size_t)f];
            const double* y = &tcY_[7 * (f / tcK_)];
            for (int a = 0; a < 6; a++) {
                double v = 0;
                for (int j = 0; j < 7; j++) v += Pf[7 * a + j] * y[j];
                z[6 * (size_t)f + a] += v;
            }
        }
    }

    void cgGather() {
        const int nt = (int)ptSplit_.size() - 1;
        pool_->run(nt, nthreads_, [&](int t, int) {
            const uint32_t lo = ptSplit_[t], hi = ptSplit_[t + 1];
            for (int64_t p = lo; p < hi; p++) {
                double u0 = 0, u1 = 0, u2 = 0;
                for (uint32_t o = P_.obs_ranges[p]; o < P_.obs_ranges[p + 1]; o++) {
                    const uint32_t img = P_.obs_image[o];
                    double Jc_b[2 * kMaxCamDof];
                    const double* Jc = jcRow(o, Jc_b);
                    double Jp_b[6];
                    const double* Jp = jpRow(o, Jp_b);
                    const uint32_t* cols = cols_[img].data();
                    const uint32_t dof = dof_[img];
                    double d0 = 0, d1 = 0;
                    for (uint32_t a = 0; a < dof; a++) {
                        const double xa = cgP_[cols[a]];
                        d0 += Jc[a] * xa;
                        d1 += Jc[dof + a] * xa;
                    }
                    u0 += Jp[0] * d0 + Jp[3] * d1;
                    u1 += Jp[1] * d0 + Jp[4] * d1;
                    u2 += Jp[2] * d0 + Jp[5] * d1;
                }
                const double* w = &W_[9 * (size_t)p];
                for (int i = 0; i < 3; i++)
                    cgV_[3 * (size_t)p + i] = w[3 * i] * u0 + w[3 * i + 1] * u1 + w[3 * i + 2] * u2;
            }
        });
    }

    // Sp = B p, then Sp -= sum_obs Acp v. A frame's rows belong to one task
    // (rig-mates share a task); the tail past the poses is summed per task.
    void cgMatvec() {
        auto tm = Clock::now();
        const int nt = (int)cgSplit_.size() - 1;
        if (!exclusive_) std::fill(cgSpIntr_.begin(), cgSpIntr_.end(), 0.0);
        const bool rigs = P_.hasRigs();
        if (rigs) std::fill(cgSp_.begin(), cgSp_.begin() + poseDim_, 0.0);
        pool_->run(nt, nthreads_, [&](int task, int) {
            double* si = exclusive_ ? nullptr : &cgSpIntr_[(size_t)task * tail_];
            for (uint32_t img = cgSplit_[task]; img < cgSplit_[task + 1]; img++) {
                const uint32_t* cols = cols_[img].data();
                const uint32_t dof = dof_[img];
                const double* B = &cgB_[(size_t)kCamBlk * img];
                for (uint32_t r = 0; r < dof; r++) {
                    double acc = 0;
                    for (uint32_t c = 0; c < dof; c++)
                        acc += B[r >= c ? pidx(r, c) : pidx(c, r)] * cgP_[cols[c]];
                    if (exclusive_ || r < 6) {
                        if (rigs) cgSp_[cols[r]] += acc;
                        else cgSp_[cols[r]] = acc;
                    } else if (std::isfinite(acc)) {
                        si[cols[r] - poseDim_] += acc;
                    }
                }
            }
        });
        prof_.bmul += lapSince(tm);
        pool_->run(nt, nthreads_, [&](int task, int) {
            double* si = exclusive_ ? nullptr : &cgSpIntr_[(size_t)task * tail_];
            double acc[kMaxCamDof];
            for (uint32_t img = cgSplit_[task]; img < cgSplit_[task + 1]; img++) {
                const uint32_t* cols = cols_[img].data();
                const uint32_t dof = dof_[img];
                std::fill(acc, acc + dof, 0.0);
                uint64_t d = camRowOff_[img];
                for (uint32_t t = P_.cam_obs_ranges[img]; t < P_.cam_obs_ranges[img + 1];
                     t++, d += 2 * dof + 6) {
                    double row_b[2 * kMaxCamDof + 6];
                    const double *Jc, *Jp;
                    const double* v = &cgV_[3 * (size_t)camObs(t, d, dof, row_b, Jc, Jp)];
                    const double d0 = Jp[0] * v[0] + Jp[1] * v[1] + Jp[2] * v[2];
                    const double d1 = Jp[3] * v[0] + Jp[4] * v[1] + Jp[5] * v[2];
                    for (uint32_t a = 0; a < dof; a++) acc[a] += Jc[a] * d0 + Jc[dof + a] * d1;
                }
                for (uint32_t r = 0; r < dof; r++) {
                    if (!std::isfinite(acc[r])) continue;
                    if (exclusive_ || r < 6) cgSp_[cols[r]] -= acc[r];
                    else si[cols[r] - poseDim_] -= acc[r];
                }
            }
        });
        prof_.scatter += lapSince(tm);
        if (hasPriors_) priorMatvec();
        prof_.priorMv += lapSince(tm);
        if (exclusive_) return;
        for (uint32_t i = 0; i < tail_; i++) {
            double s = 0;
            for (int q = 0; q < nt; q++) s += cgSpIntr_[(size_t)q * tail_ + i];
            cgSp_[poseDim_ + i] = s;
        }
        prof_.scatter += lapSince(tm);
    }

    double dot(const std::vector<double>& a, const std::vector<double>& b) {
        const int nt = taskCount(n_, 1 << 14, nthreads_);
        part_.assign(nt, 0.0);
        pool_->run(nt, nthreads_, [&](int t, int) {
            int64_t lo, hi;
            taskRange(n_, nt, t, lo, hi);
            double s = 0;
            for (int64_t i = lo; i < hi; i++) s += a[i] * b[i];
            part_[t] = s;
        });
        double s = 0;
        for (double v : part_) s += v;
        return s;
    }

    uint32_t runPCG(uint32_t maxit) {
        auto t0 = Clock::now();
        cgR_ = g_;
        std::fill(g_.begin(), g_.end(), 0.0);
        cgPrecApply(cgR_, cgZ_);
        double rho = dot(cgR_, cgZ_), rr = dot(cgR_, cgR_);
        const double tol2 = opt_.cg_tol * opt_.cg_tol * rr;
        bool conv = !(std::isfinite(rho) && rho > 0.0);
        uint32_t iters = 0;
        cgP_ = cgZ_;
        double Q = 0;  // the quadratic model at g, for cg_fin's Nash-Sofer test
        bool qstop = false;
        while (!conv && iters < maxit) {
            auto tg = Clock::now();
            cgGather();
            prof_.gather += lapSince(tg);
            cgMatvec();
            const double pAp = dot(cgP_, cgSp_);
            if (!(std::isfinite(pAp) && pAp > 0.0)) {  // lost positive-definiteness
                conv = true;
                break;
            }
            const double alpha = rho / pAp;
            const double dq = -0.5 * rho * alpha;
            Q += dq;
            const int nt = taskCount(n_, 1 << 14, nthreads_);
            pool_->run(nt, nthreads_, [&](int t, int) {
                int64_t lo, hi;
                taskRange(n_, nt, t, lo, hi);
                for (int64_t i = lo; i < hi; i++) {
                    g_[i] += alpha * cgP_[i];
                    cgR_[i] -= alpha * cgSp_[i];
                }
            });
            cgPrecApply(cgR_, cgZ_);
            const double a = dot(cgR_, cgZ_), bb = dot(cgR_, cgR_);
            const double beta = a / rho;
            rho = a;
            rr = bb;
            iters++;
            if (!(bb > tol2) || !std::isfinite(a) || !(a > 0.0)) {
                conv = true;
                break;
            }
            if (opt_.cg_model_tol > 0 && Q < 0 && iters * dq / Q < opt_.cg_model_tol) {
                conv = qstop = true;
                break;
            }
            pool_->run(nt, nthreads_, [&](int t, int) {
                int64_t lo, hi;
                taskRange(n_, nt, t, lo, hi);
                for (int64_t i = lo; i < hi; i++) cgP_[i] = cgZ_[i] + beta * cgP_[i];
            });
        }
        cgConverged_ = conv && (rr <= tol2 || qstop);
        prof_.pcg += lapSince(t0);
        prof_.pcgRuns++;
        prof_.pcgIts += iters;
        return iters;
    }

    // ================
    // back-substitution and updates
    // ================

    void dpAccum() {
        const int nt = (int)ptSplit_.size() - 1;
        pool_->run(nt, nthreads_, [&](int t, int) {
            const uint32_t lo = ptSplit_[t], hi = ptSplit_[t + 1];
            for (int64_t p = lo; p < hi; p++) {
                double* Bp = &Bp_[3 * (size_t)p];
                for (uint32_t o = P_.obs_ranges[p]; o < P_.obs_ranges[p + 1]; o++) {
                    const uint32_t img = P_.obs_image[o];
                    double Jc_b[2 * kMaxCamDof];
                    const double* Jc = jcRow(o, Jc_b);
                    double Jp_b[6];
                    const double* Jp = jpRow(o, Jp_b);
                    const uint32_t* cols = cols_[img].data();
                    const uint32_t dof = dof_[img];
                    double d0 = 0, d1 = 0;
                    for (uint32_t a = 0; a < dof; a++) {
                        const double x = g_[cols[a]];
                        d0 += Jc[a] * x;
                        d1 += Jc[dof + a] * x;
                    }
                    for (int j = 0; j < 3; j++) {
                        const double v = Jp[j] * d0 + Jp[3 + j] * d1;
                        if (std::isfinite(v)) Bp[j] -= v;
                    }
                }
            }
        });
    }

    void pointUpdate() {
        const int nt = taskCount(nPts_, 4096, nthreads_);
        pool_->run(nt, nthreads_, [&](int t, int) {
            int64_t lo, hi;
            taskRange(nPts_, nt, t, lo, hi);
            for (int64_t p = lo; p < hi; p++) {
                const double* w = &W_[9 * (size_t)p];
                const double* Bp = &Bp_[3 * (size_t)p];
                for (int i = 0; i < 3; i++) {
                    const double d = w[3 * i] * Bp[0] + w[3 * i + 1] * Bp[1] + w[3 * i + 2] * Bp[2];
                    if (std::isfinite(d)) P_.points[3 * (size_t)p + i] -= d;
                }
            }
        });
    }

    void camUpdate() {
        for (uint32_t i = 0; i < poseDim_; i++)
            if (std::isfinite(g_[i])) P_.poses[i] -= g_[i];
        for (const BAProblem::Member& m : P_.members)
            for (uint32_t i = 0, j = 0; m.n_free && i < 6; i++) {
                if (!((m.mask >> i) & 1u)) continue;
                if (std::isfinite(g_[m.ext_col + j])) P_.exts[m.ext_offset + i] -= g_[m.ext_col + j];
                j++;
            }
        for (const BAProblem::Group& g : P_.groups)
            for (uint32_t j = 0; j < g.n_intr; j++)
                if (std::isfinite(g_[g.intr_col + j])) P_.intr[g.intr_offset + j] -= g_[g.intr_col + j];
    }

    BAProblem& P_;
    SolverOptions opt_;
    SolverStats stats_;
    double lastPrior_ = 0;  // the priors' share of the last computeCost()
    Pool* pool_ = nullptr;
    int nthreads_ = 1;
    double lossParam_ = 1.0;

    uint32_t n_ = 0, poseDim_ = 0, tail_ = 0, nImg_ = 0, nPts_ = 0, nObs_ = 0;
    std::vector<uint8_t> dof_, gz_, model_, efree_, emask_;
    std::vector<uint32_t> icol_, ioff_, frame_, eoff_;  // eoff_: into exts, or kNoSlot
    std::vector<uint32_t> priorImage_;  // representative image of each CG prior group
    std::vector<std::array<uint32_t, kMaxCamDof>> cols_;
    bool exclusive_ = true;

    std::vector<int32_t> srow_;       // tail column -> shared-row slot, or -1
    std::vector<uint32_t> sharedCol_;
    uint32_t m_ = 0, exclusiveEnd_ = 0, nSharedBlk_ = 0;

    bool useCG_ = false, haveFallback_ = false, cgConverged_ = false;
    uint32_t cgMaxit_ = 100, cgIters_ = 0;

    std::vector<double> Jc_, Jp_, res_, App_, W_, Bp_, Bp0_, g_;
    std::vector<float> Jc32_, Jp32_;  // instead of Jc_ / Jp_ when jac32_
    bool jac32_ = false;
    // Observation o's Jc / Jp rows: the stored ones, or decoded into `buf`.
    const double* jcRow(uint32_t o, double* buf) const {
        if (!jac32_) return &Jc_[P_.jc_off[o]];
        const float* f = &Jc32_[P_.jc_off[o]];
        for (uint32_t k = 0, n = 2 * dof_[P_.obs_image[o]]; k < n; k++) buf[k] = f[k];
        return buf;
    }
    const double* jpRow(uint32_t o, double* buf) const {
        if (!jac32_) return &Jp_[6 * (size_t)o];
        const float* f = &Jp32_[6 * (size_t)o];
        for (int k = 0; k < 6; k++) buf[k] = f[k];
        return buf;
    }
    std::vector<double> gfull_;  // gradientConverged's d cost / d column
    double gptMax_ = 0;
    std::vector<double> poses0_, exts0_, intr0_, points0_;
    std::vector<double> sbuf_, sgbuf_, part_;
    std::vector<double> cgR_, cgZ_, cgP_, cgSp_, cgV_, cgB_, cgM_, cgGIntr_, cgSpIntr_, cgGrp_;
    // Coarse correction: frames per cluster, dimension (0: off), the run-pair
    // entries by cluster pair (as run indices), block rows per task, each
    // frame's first image, each run's first observation and its G.
    uint32_t tcK_ = 0, tcN_ = 0;
    uint64_t tcEntries_ = 0;
    std::vector<uint32_t> tcEnt_, tcKey_, tcSplit_, frameImg_, tcRun_;
    std::vector<double> tcP_, tcY_, tcDiag_;
    std::unique_ptr<double[]> tcG_;  // null when over budget: runG() per entry
    DenseSpd tcA_;
    bool tcUse_ = false, tcBuild_ = false, tcHave_ = false, tcOff_ = false;
    int tcAge_ = 0;
    double tcLambda_ = 0, lastCg_ = 0;
    static constexpr uint32_t kTcMaxDim = 4096;
    static constexpr double kTcMinIters = 12;
    std::vector<uint32_t> asmSplit_, cgSplit_, ptSplit_;
    sfm::PriorAssembler prior_;
    bool hasPriors_ = false;
    bool absCentres_ = false;
    DenseSpd S_;
    struct {
        double jac = 0, prep = 0, schur = 0, lin = 0, back = 0, cost = 0;
        double pcg = 0, gather = 0, bmul = 0, scatter = 0, priorMv = 0, prec = 0, coarse = 0;
        double dprior = 0, dfactor = 0, dtri = 0, fallback = 0;
        uint32_t pcgRuns = 0, pcgIts = 0, dsolves = 0;
        double jbackup = 0, jpass = 0, jtaskMax = 0, jtaskSum = 0, jprior = 0;
        double szero = 0, spair = 0, staskMax = 0, staskSum = 0, sfold = 0;
        double cdiag = 0, cprior = 0, cpfac = 0, cbasis = 0, casm = 0, cfac = 0;
        uint32_t passes = 0, jtasks = 0, asms = 0, stasks = 0, cbuilds = 0;
        uint64_t pairs = 0, centries = 0;
    } prof_;
    using Clock = std::chrono::steady_clock;
    static double lapSince(Clock::time_point& t) {
        const auto now = Clock::now();
        const double dt = std::chrono::duration<double>(now - t).count();
        t = now;
        return dt;
    }
    std::vector<double> taskSec_;  // per-task seconds of the last parallel region timed
    std::vector<uint64_t> taskPairs_;
    void addTaskTimes(double& maxSum, double& sum, uint32_t& count) const {
        double mx = 0;
        for (double s : taskSec_) mx = std::max(mx, s), sum += s;
        maxSum += mx;
        count += (uint32_t)taskSec_.size();
    }
    std::vector<AxisTable> frameRot_, memberRot_;  // rebuilt by every jacobianPass()
    std::unique_ptr<double[]> camRows_;  // the pass's rows in camera order (camRows32_ when jac32_)
    std::unique_ptr<float[]> camRows32_;
    std::vector<uint64_t> camRowOff_;  // per image, where its rows start
    std::vector<uint32_t> camPoint_;   // obs_point in cam_obs order
    std::vector<uint32_t> camPos_;     // each observation's index in cam_obs
    bool camCache_ = false;            // the rows fit the budget
    bool camCached() const { return camRows_ || camRows32_; }
    // cam_obs[t]'s point and rows, at d in the copy, else in place (as dense
    // reads them). buf holds 2 * kMaxCamDof + 6.
    uint32_t camObs(uint32_t t, uint64_t d, uint32_t dof, double* buf, const double*& Jc,
                    const double*& Jp) const {
        if (!camCached()) {
            const uint32_t o = P_.cam_obs[t];
            Jc = jcRow(o, buf);
            Jp = jpRow(o, buf + 2 * kMaxCamDof);
            return P_.obs_point[o];
        }
        if (camRows_) {
            Jc = &camRows_[d];
        } else {
            for (uint32_t k = 0; k < 2 * dof + 6; k++) buf[k] = camRows32_[d + k];
            Jc = buf;
        }
        Jp = Jc + 2 * dof;
        return camPoint_[t];
    }
};

}  // namespace bacpu
