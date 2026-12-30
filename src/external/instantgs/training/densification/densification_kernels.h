// Modified for Spirula Studio. See README.md for the integration and upstream revision.
#pragma once
#include <cstddef>
#include <cstdint>
#include <cuda_fp16.h>
#include <cuda_runtime_api.h>
#include "common/formats.h"

enum StructureEventCount : int {
	kEvClone = 0, kEvSplit = 1, kEvTotal = 2, kEvFlag = 3, kEvFits = 4, kEvSurvivors = 5, kEvCount = 6 };
constexpr int kSplitParentThreads = 128;
constexpr int kSplitParentLanes = 8;
static_assert(32 % kSplitParentLanes == 0 && kSplitParentThreads % 32 == 0, "a parent group lies inside one warp");
struct CloneAppendField
{
	unsigned char* base;
	long long element_bytes;
};
constexpr int kCloneAppendMaxFields = 8;
struct CloneAppendPlan
{
	CloneAppendField fields[kCloneAppendMaxFields];
	int count;
};
constexpr int kDensifyProbeTensorsMax = 4;
struct DensifyProbeArgs
{
	unsigned int* tensors[kDensifyProbeTensorsMax];
	int probe_words[kDensifyProbeTensorsMax];
	int count;
	const long long* retired;
	const long long* retired_count;
};
struct AllGaussians
{
	int n;
};
struct DensifyGaussians
{
	int n;
	const long long* count;
	long long capacity;
};
struct StructureEventGaussians
{
	int n;
	const long long* event_counts_and_flags;
};

constexpr int kBoundsThreads = 256;
constexpr int kBoundsMaxBlocks = 1024;
struct MortonGaussianCount
{
	const long long* count;
	const long long* gate;
	long long lo, hi;
};

struct DensificationStats;
struct FreqStats;
struct ProbeCount;
struct vec4;

struct RelocationPolicy {
    int stale = 0, limit = 0;
    float min_weight = 0.f;
    bool by_opacity = true;
};

struct LongAxisScore
{
	float base, weight, ratio_epsilon;
};

struct SelectLongAxisParentsArgs
{
	int n_points;
	const DensificationStats* densification_stats;
	float grad_threshold;
	bool* densify_parent_mask;
	const float* opacity;
	float densify_child_opacity_scale;
	float prune_min_opacity;
	LongAxisScore score;
	const float* log_scales;
	float split_log_scale;
	unsigned min_support;
};

struct StructureDensifySelectArgs
{
	int n_points;
	const DensificationStats* densification_stats;
	const FreqStats* freq_stats;
	const float* scaling_raw;
	float split_ratio_grad_threshold;
	float split_ratio_threshold;
	float prune_ratio_threshold;
	float structure_grad_threshold;
	float structure_grad_abs_threshold;
	float dense_extent_threshold;
	float importance_score_threshold;
	int min_prune_views;
	bool* final_clone_mask;
	bool* split_candidates;
	bool* prune_mask;
};

struct PlanSplitGridArgs
{
	int n;
	const long long* gaussians;
	const long long* count;
	const FreqStats* freq_stats;
	int* split_k;
	long long* full;
};

struct SplitParentKeepCountArgs
{
	int n;
	const long long* count;
	const long long* gaussians;
	const int* split_k;
	const long long* full;
	const int* probe_slot;
	const ProbeCount* probe_count;
	const float* probe_lossgrad;
	float probe_split_ratio_threshold;
	float probe_loss_ratio_threshold;
	float loss_eps;
	unsigned int* keep_bits;
	long long* repeats;
	unsigned long long* flag;
};

struct SplitPlanTotalsArgs
{
	const long long* starts;
	const long long* repeats;
	long long* event_counts_and_flags;
	long long n;
	long long capacity;
	int probes;
	long long probe_used;
};

struct DensifyAndCloneArgs
{
	CloneAppendPlan plan;
	const long long* event_counts_and_flags;
	const long long* gaussians;
	long long n;
	int* slot;
	long long probe_used;
};

struct DensifyAndSplitArgs
{
	const long long* event_counts_and_flags;
	int n;
	long long probe_used;
	const long long* split_indices;
	const int* split_k;
	const long long* starts;
	const unsigned int* keep_bits;
	long long* child_parents;
	bool* parents_with_children;
	float* xyz_storage;
	float* scaling_storage;
	vec4* rotation_storage;
	float3* dc_storage;
	float* opacity_storage;
	int* probe_slot;
	float structure_child_scale_power;
	float structure_child_opacity_scale;
};

struct LongAxisSplitArgs
{
	const long long* parents_count;
	long long capacity;
	const long long* split_indices;
	int n_old;
	float log_long_axis_scale;
	float log_other_axis_scale;
	float densify_child_opacity_scale;
	float densify_child_offset;
	float* xyz;
	float* scaling_raw;
	vec4* rotation_raw;
	float3* dc;
	float* opacity_raw;
	unsigned int split_blocks;
	DensifyProbeArgs probes;
	Divisor probe_windows;
	int* slot;
	long long probe_used;
};

template <typename Live>
struct PruneMaskArgs
{
	int gaussian_count;
	Live live;
	const float* opacity;
	const float* scaling;
	float min_opacity;
	int max_scale_gate;
	float max_scale;
	int n_custom;
	const bool* custom_prune;
	const bool* parents_with_children;
	bool* out;
};

struct DensityEventKinds
{
	bool structure = false, structure_with_optimizer_prune = false;
	bool long_axis = false, long_axis_with_opacity_gate = false;
	bool opacity_prune = false, opacity_decay = false;
	bool gathers_adam_states = false, probes = false;

	bool anyStructure() const { return structure || structure_with_optimizer_prune; }
	bool anyLongAxis() const { return long_axis || long_axis_with_opacity_gate; }
	bool movesGaussians() const { return anyStructure() || anyLongAxis() || opacity_prune; }
};
struct LoadScratch;

namespace DENSIFICATION
{
void loadEventKernels(const DensityEventKinds& events);
void selectLongAxisParents(const SelectLongAxisParentsArgs& args, cudaStream_t stream);
void structureDensifySelect(const StructureDensifySelectArgs& args, cudaStream_t stream);

long long optimizerPruneWorkspaceWords(int capacity);
void limitSplitParents(int n, int budget, const DensificationStats* stats, const FreqStats* frequency,
	bool* clones, bool* splits, bool* selected, unsigned int* workspace, cudaStream_t stream);
void markOpacityPrune(int n, int remove, const float* logits, bool* prune_mask, unsigned int* workspace,
	cudaStream_t stream);
int relocate(int n, RelocationPolicy policy, int budget, unsigned step, float min_alpha, float donor_alpha,
    const DensificationStats* stats, const float* logits, bool* dead, bool* parents, bool* selected,
    unsigned int* workspace, cudaStream_t stream);
void markOptimizerPrune(int P, int max_remove, const float* opacity_raw,
	const float2* opacity_moments,
	bool* prune_mask, const bool* clones, const bool* splits, const DensificationStats* densification_stats,
	int moments_zeroed_step, int moment_step, float beta2, float exclude_opacity_below, float denominator_floor,
	unsigned int* workspace, cudaStream_t stream);

void planSplitGrid(const PlanSplitGridArgs& args, cudaStream_t stream);
void splitParentKeepCount(const SplitParentKeepCountArgs& args, cudaStream_t stream);
void splitPlanTotals(const SplitPlanTotalsArgs& args, cudaStream_t stream);
void densifyAndClone(const DensifyAndCloneArgs& args, cudaStream_t stream);
void densifyAndSplit(long long children, const DensifyAndSplitArgs& args, cudaStream_t stream);
void longAxisSplit(const long long* parents_count, long long capacity, const long long* split_indices, int n_old,
	float densify_child_shrink, float densify_child_opacity_scale, float densify_child_offset, float other_axis_scale, float* xyz,
	float* scaling_raw, float* rotation_raw, float* dc, float* opacity_raw,
	const DensifyProbeArgs& probes, int* slot, long long probe_used, cudaStream_t stream);
void pruneMask(const PruneMaskArgs<AllGaussians>& args, cudaStream_t stream);
void markSurvivors(const PruneMaskArgs<DensifyGaussians>& args, cudaStream_t stream);
void markSurvivors(const PruneMaskArgs<StructureEventGaussians>& args, cudaStream_t stream);

int mortonBoundsBlocks(long long upper);
void mortonOrder(const float* xyz, const int64_t* kept, const MortonGaussianCount& live, unsigned int cap, int blocks,
	float* partial, uint64_t* keys, uint32_t* high, unsigned int* count, int64_t* ordered_gaussians, void* sort_temp,
	cudaStream_t stream);

}

constexpr int kReadbackWords = 8;
void loadEventSelectionKernels(const DensityEventKinds& events, const LoadScratch& scratch);
void loadEventReadbackKernel();
void launchEventReadback(const int64_t* dev, int words, int64_t* mapped, unsigned int seq, cudaStream_t stream);
cudaError_t flaggedGaussians(void* scratch, size_t& bytes, bool* flags, int64_t* gaussians, int64_t* count,
	int n, cudaStream_t stream);
cudaError_t unprunedGaussians(void* scratch, size_t& bytes, const bool* flags, int64_t* gaussians, int64_t* count,
	int n, cudaStream_t stream);
cudaError_t exclusiveChildSum(void* scratch, size_t& bytes, int64_t* repeats, int64_t* starts, int n,
	cudaStream_t stream);
