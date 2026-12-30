// Modified for Spirula Studio: native CUDA storage and execution.
#pragma once
#include "NativeBuffer.h"
#include <array>
#include <cstdint>
#include <memory>
#include <map>
#include <tuple>
#include <utility>
#include <vector>
#include "scene.h"
#include "training/optimizer.h"
#include "training/storage/storage_kernels.h"

constexpr igs::ScalarType kParamDtype = igs::kFloat;
constexpr igs::ScalarType kShRestValueDtype = igs::kChar;
constexpr igs::ScalarType kAdamElementDtype = igs::kShort;
constexpr igs::ScalarType kAdamRgbDtype = igs::kInt;
constexpr igs::ScalarType kAdamExponentDtype = igs::kChar;

inline const long long* int64Data(const igs::Tensor& t) { return (const long long*)t.data_ptr<int64_t>(); }

namespace instantgs { struct TrainingStorage; }

namespace STORAGE
{
struct InitialAttributes {
	igs::Tensor features_dc, sh_rest, scales, rotations, opacity_logits;
};
InitialAttributes CreateFromPcdCUDA(
	const igs::Tensor &colors, const igs::Tensor &dist2, const double min_dist2, const double opacity,
	const double sh_c0, bool higher_sh = true);
void AppendBboxFacesCUDA(igs::Tensor &xyz, igs::Tensor &features_dc, igs::Tensor &sh_rest,
	igs::Tensor &scaling, igs::Tensor &rotation, igs::Tensor &opacity, int64_t start,
	const std::vector<double> &low, const std::vector<double> &high, int64_t grid, double opacity_value);

void ZeroTensorsCUDA(const std::vector<igs::Tensor> &tensors);
using GatherTensors = std::pair<igs::Tensor, igs::Tensor>;

struct GatherCopy {
	GatherTensors tensors;
	GatherMode mode;
};
enum class MomentGroup { Xyz, Sh, Opacity, Scale, Rotation };
struct GatherState {
	MomentGroup group;
	GatherTensors moments, exponents;
};
struct GatherWave {
	std::vector<GatherCopy> copies;
	std::vector<GatherState> states;
};
struct GatherArgs {
	std::vector<GatherWave> waves;
	int64_t sh_rest_coefficients = 0, adam_coefficients = 0;
	unsigned int rounding_step = 0;
	bool moment_reset = false;
	int64_t moment_reset_from = 0;
};
void GatherGaussiansMappedCUDA(const GatherArgs& gather, const igs::Tensor &indices,
	const ShRestSourceMap &sh_rest_sources);
void CopyStorageRangeCUDA(const igs::Tensor &source, const igs::Tensor &destination, const int64_t elements,
	const bool zero_tail);
void CompactProbeTensorsCUDA(const std::vector<igs::Tensor> &sources, const std::vector<igs::Tensor> &destinations,
	igs::Tensor &slot, const int64_t n);
void DecayOpacityCUDA(igs::Tensor &opacity, const double decay, const std::vector<igs::Tensor> &moment_tensors);
void ResetOpacityCUDA(igs::Tensor &opacity, const double ceiling,
	const std::vector<igs::Tensor> &moment_tensors, igs::Tensor &slot);

void AssignProbeSlotsCUDA(igs::Tensor &slots, const int64_t first);

enum StorageTensor {
	kXyz, kDc, kRest, kOpacity, kScale, kRotation,
	kDensity, kFreqStats, kProbeCount, kProbeLossgrad, kProbeSlot,
	kXyzMoments, kXyzExponents, kShRest, kShExponents, kOpacityMoments, kOpacityExponents,
	kScaleMoments, kScaleExponents, kRotationMoments, kRotationExponents, kStorageTensorCount
};
using StorageTensors = std::array<igs::Tensor, kStorageTensorCount>;

inline bool probeSlotIndexed(StorageTensor slot)
{
	return slot == kProbeCount || slot == kProbeLossgrad;
}

// Gathers write only the active coefficients of the SH records, so every buffer of them starts as zeros.
inline bool shRecords(StorageTensor slot)
{
	return slot == kRest || slot == kShRest || slot == kShExponents;
}

struct StorageView {
	igs::Tensor view;
	StorageTensor tensor;
};

struct GatherRequest {
	bool structure, densification;
	int64_t adam_coefficients, parameter_coefficients;
	bool moment_reset;
	bool keep_visibility = false;
	int64_t moment_reset_from;
	unsigned int rounding_step;
};

void gatherGaussians(instantgs::TrainingStorage& storage, const GatherRequest& request,
	const igs::Tensor& indices, const ShRestSourceMap& sh_rest_sources, bool reblock_only = false);
// Compaction can hold two planes and both replacements at once.
constexpr bool probeFitsDeviceBudget(size_t plane, size_t available, size_t total)
{
    return plane <= available / 16 && plane <= total / 64;
}

igs::Tensor probeBuffer(const igs::Shape& shape, igs::TensorOptions options);
void compactProbeTensors(instantgs::TrainingStorage& storage, int64_t gaussian_count);

}

namespace instantgs {

struct RetainedStatistics {
	bool structure, densification;
};

struct TrainingStatistics {
	igs::Tensor densification_statistics, freq_stats, probe_count, probe_lossgrad_sum, probe_slot;
};

struct RasterModelBindings {
	GaussianParameters parameters;
	TrainingStatistics statistics;
	MainAdamTensors adam;
	ShAdamTensors sh;
};

struct TrainingGaussians {
	TrainingStorage& storage;
	const RasterModelBindings& model;
	MainAdamSteps& adam;
	int64_t live;
	bool probes;
};

struct TrainingStorage {
	STORAGE::StorageTensors tensors;
	igs::Tensor reorder_workspace;
	std::vector<STORAGE::StorageView> bindings;
	MainAdamSteps adam;
	igs::Tensor opacity, empty_indices;
	int64_t gaussian_count, capacity, probe_slots_used, moments_zeroed_step = 0;
	RasterModelBindings raster_bindings;
	igs::Tensor optimizer_prune_workspace;
	bool probes;
	int64_t growth_target = 0;
	void markOptimizerPrune(igs::Tensor prune, const igs::Tensor& clones, const igs::Tensor& splits,
		int64_t iteration, double prune_fraction,
		double min_opacity, float denominator_floor, bool release);
};

struct StorageSettings {
	double probe_split_ratio_threshold, adam_beta1, adam_beta2, adam_eps, feature_lr, feature_rest_lr, opacity_lr;
	int64_t growth_target = 0;
};

std::shared_ptr<TrainingStorage> createTrainingStorage(const GaussianParameters& model, const StorageSettings& settings,
		RetainedStatistics statistics, int64_t initial_capacity, const std::vector<double>& xyz_lr,
		const std::vector<double>& scaling_lr, const std::vector<double>& rotation_lr);
void addInitialGaussians(TrainingStorage& storage, int degree, bool sample_bbox_faces, const float* points);
TrainingGaussians trainingGaussians(TrainingStorage& storage);
int64_t growStorage(TrainingStorage& storage, int64_t old_capacity, int64_t need, int64_t gaussian_count,
		int64_t probe_slots_used);
void rebindGaussians(TrainingStorage& storage, int64_t live, int64_t probe_slots_used);
void rebindDensityGaussians(TrainingStorage& storage, int64_t live);
std::vector<igs::Tensor> momentTensors(const STORAGE::StorageTensors& tensors, int64_t gaussian_count);
STORAGE::GatherRequest historyGatherRequest(TrainingStorage& storage, RetainedStatistics retain, int64_t coefficients,
		int64_t iteration);

}
