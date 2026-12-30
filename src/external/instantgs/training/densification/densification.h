// Modified for Spirula Studio: native CUDA storage and execution.
#pragma once
#include "NativeBuffer.h"
#include <optional>
#include "training/densification/densification_kernels.h"
#include "training/storage/storage.h"

namespace instantgs {

struct StructureSelection {
  double split_ratio_grad_threshold, split_ratio_threshold, prune_ratio_threshold, structure_grad_threshold,
    structure_grad_abs_threshold, dense_extent_threshold, importance_score_threshold;
  int min_prune_views = 1;
};

struct FreqSettings {
  double freq_opacity_threshold, freq_grad_threshold, eta_high_threshold, eta_low_threshold, probe_radius;
};

struct StructureDensity {
  StructureSelection selection;
  double probe_split_ratio_threshold, probe_loss_ratio_threshold, structure_child_opacity_scale,
    structure_child_scale_power;
};

struct LongAxisDensity {
  double densify_split_threshold, split_log_scale;
  double densify_child_shrink, densify_child_opacity_scale, densify_child_offset, densify_prune_min_opacity;
  unsigned min_support = 0;
  double other_axis_scale = 0., min_parent_opacity = 0.;
};

enum class DensityKind { None, Structure, StructureWithOptimizerPrune, LongAxis, LongAxisWithOpacityGate };
enum class OpacityDecayPlacement { None, DuringLongAxisRebind, AfterStructureCap, Standalone };
enum class EmaOrder { None, AfterAdamWithoutDensity, AfterDensity };

inline bool usesOptimizerPrune(DensityKind kind)
{
  return kind == DensityKind::StructureWithOptimizerPrune;
}

inline bool isStructure(DensityKind kind)
{
  return kind == DensityKind::Structure || usesOptimizerPrune(kind);
}

struct DensityStep {
  DensityKind kind;
  OpacityDecayPlacement opacity_decay_placement;
  bool opacity_prune, scheduled, moves_gaussians, invalidates_tile_order, downscaled_target;
  bool reuse_morton_order_if_unchanged;
  EmaOrder ema_order;
  double optimizer_prune_fraction;
};

struct DensitySettings {
  StructureDensity structure;
  LongAxisDensity long_axis;
  double opacity_reset_decay;
  int64_t structure_stats_until_iter, densification_stats_until_iter;
  double prune_min_opacity, prune_max_scale;
  int max_new_splats = -1;
  RelocationPolicy relocation{};
};

struct CompiledDensityEvent {
  int64_t iteration;
  DensityStep plan;
  RetainedStatistics retained_statistics;
  int64_t sh_rest_coefficients;
  bool release_optimizer_prune_workspace;
};

struct DensityPlan {
  std::vector<DensityStep> steps;
  int64_t last_optimizer_prune = -1;
  int64_t downscaled_release_iteration = 0;
  int64_t window_steps = 0;

  std::optional<CompiledDensityEvent> event(int64_t iteration, int sh_degree, const DensitySettings& settings) const;
};

int densifyAndPruneGaussians(TrainingStorage& storage, bool probes, const DensitySettings& settings,
    const CompiledDensityEvent& event);
igs::Tensor opacityPruneMask(const float* opacity, int n, int capacity);
void gatherMortonOrderedGaussians(TrainingStorage& storage, RetainedStatistics retain, int64_t coefficients,
    const igs::Tensor& prune_mask, bool reuse_morton_order_if_unchanged, int64_t iteration);
void finishStructurePruning(TrainingStorage& storage, const DensitySettings& settings, const CompiledDensityEvent& event);
}

void loadDensityEventKernels(const DensityEventKinds& events, const LoadScratch& scratch);
void GatherInitialGaussiansCUDA(int64_t live, instantgs::TrainingStorage& storage,
    const STORAGE::GatherRequest& gather);
