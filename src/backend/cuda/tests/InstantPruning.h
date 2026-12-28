#pragma once
#include "training/densification/densification.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <random>

namespace {
void checkOpacitySelection(std::vector<float> logits, int capacity) {
    const int n = int(logits.size());
    auto input = igs::tensor(logits, {});
    auto mask = instantgs::opacityPruneMask(input.data_ptr<float>(), n, capacity);
    std::vector<unsigned char> drop(n);
    SS_IGS_CUDA(cudaMemcpy(drop.data(), mask.data_ptr(), n, cudaMemcpyDeviceToHost));
    for (float& x : logits)
        if (std::isnan(x)) x = -std::numeric_limits<float>::infinity();
    auto sorted = logits;
    std::sort(sorted.begin(), sorted.end());
    const float cut = sorted[n - capacity - 1];
    const auto [first, last] = std::equal_range(sorted.begin(), sorted.end(), cut);
    const int remove = n - capacity - int(first - sorted.begin());
    const int count = int(last - first);
    int tied = 0, removed = 0, total = 0;
    for (int i = 0; i < n; ++i) {
        total += drop[i];
        if (logits[i] == cut) {
            ++tied;
            removed += drop[i];
            if (std::abs(removed - double(tied) * remove / count) > .500001)
                throw std::runtime_error("opacity ties biased towards a spatial prefix");
        } else if (drop[i] != (logits[i] < cut)) {
            throw std::runtime_error("opacity selection changed the score order");
        }
    }
    if (total != n - capacity) throw std::runtime_error("incorrect InstantGS capacity");
}

void checkStructureReset(bool retain) {
    using namespace instantgs;
    constexpr int n = 32;
    std::vector<float> positions(3*n), logits(n);
    std::vector<DensificationStats> stats(n);
    for (int i = 0; i < n; ++i) {
        positions[3*i] = float(i);
        logits[i] = i == 0 ? -10.f : 6.f - .1f*i;
        stats[i].ever_visible = 1;
        stats[i].moment_start_step = 1;
        stats[i].detail_hits = 1;
        stats[i].detail = 4000;
    }
    GaussianParameters model{igs::tensor(positions, {}).view({n,3}), igs::tensor(logits, {}).view({n,1}),
        igs::zeros({n,3}, {}), igs::zeros({n,4}, {}), igs::zeros({n,1,3}, {}), igs::zeros({n,kShRestRows}, {igs::kChar})};
    const std::vector<double> rates(4, .01);
    auto s = createTrainingStorage(model, {.6,.6,.9985,1e-8,.0025,.00065,.025}, {true,true}, n, rates, rates, rates);
    SS_IGS_CUDA(cudaMemcpy(s->tensors[STORAGE::kDensity].data_ptr(), stats.data(), n*sizeof(DensificationStats),
                          cudaMemcpyHostToDevice));
    auto& mv = s->raster_bindings.adam.moments[ADAM::kScale];
    std::vector<float> history(6*n,1.f);
    SS_IGS_CUDA(cudaMemcpy(mv.data_ptr(),history.data(),6*n*sizeof(float),cudaMemcpyHostToDevice));
    DensitySettings settings{};
    settings.prune_min_opacity = .01;
    CompiledDensityEvent event{};
    event.plan.kind = DensityKind::Structure;
    event.retained_statistics = {retain, true};
    event.iteration = 2;
    densifyAndPruneGaussians(*s, true, settings, event);
    if (s->gaussian_count != n-1) throw std::runtime_error("structure low-opacity pruning failed");
    {
        SS_IGS_CUDA(cudaMemcpy(history.data(),mv.data_ptr(),6*(n-1)*sizeof(float),cudaMemcpyDeviceToHost));
        for (int j=0; j<6*(n-1); ++j) {
            if (history[j] != 1.f) throw std::runtime_error("lost scale momentum on structure gather");
            history[j] = float(j+1);
        }
        SS_IGS_CUDA(cudaMemcpy(mv.data_ptr(),history.data(),6*(n-1)*sizeof(float),cudaMemcpyHostToDevice));
    }
    SS_IGS_CUDA(cudaMemcpy(stats.data(),s->tensors[STORAGE::kDensity].data_ptr(),
        (n-1)*sizeof(DensificationStats),cudaMemcpyDeviceToHost));
    for (int i=0; i<n-1; ++i)
        if (stats[i].moment_start_step != 1 || stats[i].ever_visible)
            throw std::runtime_error("structure gather lost age or kept stale visibility");
    for (int i=0; i<n-1; ++i)
        if (stats[i].detail != 0 || stats[i].detail_hits != 0)
            throw std::runtime_error("structure gather kept stale detail votes");
    auto mask = opacityPruneMask(s->opacity.data_ptr<float>(), n-1, n/2);
    gatherMortonOrderedGaussians(*s, event.retained_statistics, 0, mask, false, event.iteration);
    finishStructurePruning(*s, settings, event);
    event.plan.kind = DensityKind::None;
    event.plan.opacity_decay_placement = OpacityDecayPlacement::Standalone;
    settings.opacity_reset_decay = .9;
    densifyAndPruneGaussians(*s,retain,settings,event);
    if (s->moments_zeroed_step != 0) throw std::runtime_error("global Adam restart on opacity decay");
    {
        SS_IGS_CUDA(cudaMemcpy(history.data(),mv.data_ptr(),6*(n/2)*sizeof(float),cudaMemcpyDeviceToHost));
        for (int j=0; j<6*(n/2); ++j)
            if (history[j] != float(j+1)) throw std::runtime_error("lost scale momentum on capacity prune");
    }
    SS_IGS_CUDA(cudaMemcpy(positions.data(), model.xyz.data_ptr(), 3*n/2*sizeof(float), cudaMemcpyDeviceToHost));
    SS_IGS_CUDA(cudaMemcpy(logits.data(), model.opacity.data_ptr(), n/2*sizeof(float), cudaMemcpyDeviceToHost));
    for (int i = 0; i < n/2; ++i)
        if (positions[3*i] != i+1 || !(std::abs(logits[i] - std::log(.72f/.28f)) < 1.e-4f))
            throw std::runtime_error("structure reset must follow capacity pruning");

    if (!retain) return;
    auto& adam = s->raster_bindings.adam;
    auto& moments = adam.moments[ADAM::kOpacity];
    std::vector<float> op_state(n,1.f);
    SS_IGS_CUDA(cudaMemcpy(moments.data_ptr(),op_state.data(),n*sizeof(float),cudaMemcpyHostToDevice));
    for (auto& row : stats) {
        row.ever_visible = 1;
        row.detail_hits = 2;
        row.detail = 8191;
        row.moment_start_step = 2;
    }
    SS_IGS_CUDA(cudaMemcpy(s->tensors[STORAGE::kDensity].data_ptr(), stats.data(),
        (n/2)*sizeof(DensificationStats), cudaMemcpyHostToDevice));
    settings.structure.selection.dense_extent_threshold = 2.;
    settings.max_new_splats = 0;
    event.iteration = 3;
    event.plan.kind = DensityKind::StructureWithOptimizerPrune;
    event.plan.opacity_decay_placement = OpacityDecayPlacement::None;
    event.plan.optimizer_prune_fraction = .25;
    densifyAndPruneGaussians(*s, true, settings, event);
    if (s->gaussian_count != 3*n/8)
        throw std::runtime_error("zero split budget blocked optimizer pruning");
}

void checkRelocation() {
    constexpr int n = 9;
    auto logits = igs::tensor(std::vector<float>{-9,0,0,-10,0,0,0,0,0},{});
    DensificationStats rows[n]{};
    for (auto& s : rows) {
        s.last_hit = 999;
        s.max_weight = .5f;
    }
    rows[1].last_hit = 200;
    rows[2].max_weight = .01f;
    rows[3].moment_start_step = 950;
    rows[1].detail_hits = rows[2].detail_hits = 2;
    rows[1].detail = rows[2].detail = 8191;
    for (int i=4; i<8; ++i) rows[i].supported_steps = 2;
    auto stats = igs::zeros({n,kDensificationStatsWords},{igs::kInt});
    auto* p = stats.data_ptr<DensificationStats>();
    SS_IGS_CUDA(cudaMemcpy(p,rows,sizeof(rows),cudaMemcpyHostToDevice));
    auto mask = instantgs::opacityPruneMask(logits.data_ptr<float>(),n,n-1);
    bool out[2*n];
    SS_IGS_CUDA(cudaMemcpy(out,mask.data_ptr(),n,cudaMemcpyDeviceToHost));
    if (out[0] || !out[3]) throw std::runtime_error("capacity prune skipped the lowest opacity");
    auto work = igs::empty({DENSIFICATION::optimizerPruneWorkspaceWords(n)},{igs::kInt});
    auto flags = igs::zeros({3,n},{igs::kBool});
    auto* drop = flags.data_ptr<bool>();
    auto classify = [&] {
        SS_IGS_CUDA(cudaMemset(drop,0,3*n*sizeof(bool)));
        return DENSIFICATION::relocate(n,{500,4,.05f,true},0,1000,.005f,.05f,p,logits.data_ptr<float>(),
            drop,drop+n,drop+2*n,work.data_ptr<unsigned>(),nullptr);
    };
    if (classify() != 4) throw std::runtime_error("wrong dead count");
    SS_IGS_CUDA(cudaMemcpy(out,drop,2*n,cudaMemcpyDeviceToHost));
    for (int i=0; i<n; ++i)
        if (out[i] != (i<4) || out[n+i] != (i>=4 && i<8))
            throw std::runtime_error("unpaired dead row or donor");

    using namespace instantgs;
    std::vector<float> positions(3*n), rotation(4*n);
    for (int i=0; i<n; ++i) {
        positions[3*i] = float(i);
        rotation[4*i] = 1.f;
    }
    GaussianParameters model{igs::tensor(positions,{}).view({n,3}), logits.view({n,1}),
        igs::zeros({n,3},{}), igs::tensor(rotation,{}).view({n,4}), igs::zeros({n,1,3},{}),
        igs::zeros({32,kShRestRows},{igs::kChar})};
    const std::vector<double> rates(4,.01);
    auto state = createTrainingStorage(model,{.6,.6,.9985,1e-8,.0025,.00065,.025,0},
        {false,true},n,rates,rates,rates);
    SS_IGS_CUDA(cudaMemcpy(state->tensors[STORAGE::kDensity].data_ptr(),rows,sizeof(rows),cudaMemcpyHostToDevice));
    auto& pos = state->raster_bindings.adam.moments[ADAM::kXyz];
    if (pos.nbytes() != 6*n*sizeof(float)) throw std::runtime_error("wrong position Adam layout");
    auto& mv = state->raster_bindings.adam.moments[ADAM::kScale];
    std::vector<float> history(6*n,1.f);
    SS_IGS_CUDA(cudaMemcpy(mv.data_ptr(),history.data(),6*n*sizeof(float),cudaMemcpyHostToDevice));
    DensitySettings settings{};
    SS_IGS_CUDA(cudaMemcpy(pos.data_ptr(),history.data(),6*n*sizeof(float),cudaMemcpyHostToDevice));
    settings.prune_min_opacity = .005;
    settings.long_axis = {.001,2.,.5,.55,.5,.005,2,.85,.05};
    settings.max_new_splats = 0;
    settings.relocation = {500,4,.05f,true};
    CompiledDensityEvent event{};
    event.plan.kind = DensityKind::LongAxisWithOpacityGate;
    event.plan.opacity_decay_placement = OpacityDecayPlacement::DuringLongAxisRebind;
    event.plan.opacity_prune = true;
    settings.opacity_reset_decay = .9;
    event.retained_statistics = {false,true};
    event.iteration = 1000;
    densifyAndPruneGaussians(*state,false,settings,event);
    if (state->gaussian_count != n) throw std::runtime_error("relocation changed population");
    SS_IGS_CUDA(cudaMemcpy(rows,state->tensors[STORAGE::kDensity].data_ptr(),sizeof(rows),cudaMemcpyDeviceToHost));
    SS_IGS_CUDA(cudaMemcpy(history.data(),mv.data_ptr(),6*n*sizeof(float),cudaMemcpyDeviceToHost));
    SS_IGS_CUDA(cudaMemcpy(positions.data(),model.xyz.data_ptr(),3*n*sizeof(float),cudaMemcpyDeviceToHost));
    std::vector<float> position_history(6*n);
    SS_IGS_CUDA(cudaMemcpy(position_history.data(),pos.data_ptr(),6*n*sizeof(float),cudaMemcpyDeviceToHost));
    if (position_history != history) throw std::runtime_error("position momentum lost on relocation");
    int births = 0;
    for (int i=0; i<n; ++i) {
        const bool child = rows[i].moment_start_step == 1000;
        births += child;
        if (positions[3*i] < 3.4f) throw std::runtime_error("dead position survived relocation");
        for (int j=0; j<6; ++j)
            if (history[6*i+j] != float(!child)) throw std::runtime_error("relocation momentum mismatch");
    }
    if (births != 4) throw std::runtime_error("only relocation destinations should start fresh");
}

void checkInstantPruning() {
    checkRelocation();
    const float inf = std::numeric_limits<float>::infinity();
    checkOpacitySelection({inf, -inf, 4.f, 3.f, std::numeric_limits<float>::quiet_NaN()}, 1);
    checkOpacitySelection({-0.f, 0.f, -0.f, 0.f}, 2);
    checkOpacitySelection(std::vector<float>(139107, 1.4f), 60001);
    checkOpacitySelection(std::vector<float>(8193, inf), 1);
    std::mt19937 rng(42);
    std::vector<float> scores(32771);
    for (float& x : scores) x = std::uniform_real_distribution<float>(-6.f, 9.f)(rng);
    for (int keep : {1, 21003, 32770}) checkOpacitySelection(scores, keep);
    for (float& x : scores) x = std::round(x);
    checkOpacitySelection(scores, 17823);
    checkStructureReset(true);
    checkStructureReset(false);
}
}
