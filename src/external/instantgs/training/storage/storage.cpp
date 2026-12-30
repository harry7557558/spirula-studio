#include "NativeBuffer.h"
#include "core/Env.h"
#include "core/HostMemory.h"
// Modified for Spirula Studio: native CUDA storage and execution.
#include "training/storage/storage.h"
#include "training/densification/densification.h"
#include "training/densification/statistics_kernels.h"
#include "training/adam.h"
#include "common/cuda.h"
#include <algorithm>
#include <cmath>
#include <optional>

// Probe planes are accessed only at structure samples, splits and compaction.
igs::Tensor STORAGE::probeBuffer(const igs::Shape& shape, igs::TensorOptions options)
{
  const int64_t count = igs::elements(shape);
  const size_t bytes = count * igs::bytes(options.type);
  if (bytes >= (64ull << 20) && !spirula::env_on("INSTANTGS_DEVICE_PROBES")) {
    if (!spirula::env("INSTANTGS_DEVICE_PROBES")) {
      size_t available = 0, total = 0;
      SS_IGS_CUDA(cudaMemGetInfo(&available, &total));
      if (probeFitsDeviceBudget(bytes, available, total)) return igs::empty(shape, options);
    }
    const auto host = spirula::hostMemory();
    int mapped = 0;
    SS_IGS_CUDA(cudaDeviceGetAttribute(&mapped, cudaDevAttrCanMapHostMemory, igs::deviceIndex()));
    // Budget both planes and their replacements during compaction, leaving headroom for the loader.
    if (mapped && bytes <= std::min(host.available, host.commit) / 8 && bytes <= host.total / 16) {
      igs::Tensor buffer({0}, options);
      void *cpu = nullptr, *device = nullptr;
      const auto status = cudaHostAlloc(&cpu, bytes, cudaHostAllocMapped);
      if (status == cudaSuccess) {
        const auto address = cudaHostGetDevicePointer(&device, cpu, 0);
        buffer.adopt(device, cpu, [](void* ptr){ cudaFreeHost(ptr); });
        SS_IGS_CUDA(address);
        buffer.resizeMapped(count);
        return buffer.view(shape);
      }
      if (status != cudaErrorMemoryAllocation) SS_IGS_CUDA(status);
      cudaGetLastError();
    }
  }
  return igs::empty(shape, options);
}

namespace instantgs {

using namespace STORAGE;

constexpr struct ParameterTensor {
  StorageTensor slot, moments;
  igs::Tensor GaussianParameters::*field;
  ADAM::Group adam_group;
} kParameterTensors[] = {
    {kXyz, kXyzMoments, &GaussianParameters::xyz, ADAM::kXyz},
    {kDc, kShRest, &GaussianParameters::dc, ADAM::kDc},
    {kRest, kShRest, &GaussianParameters::sh_rest, ADAM::kGroups},
    {kOpacity, kOpacityMoments, &GaussianParameters::opacity, ADAM::kOpacity},
    {kScale, kScaleMoments, &GaussianParameters::scaling, ADAM::kScale},
    {kRotation, kRotationMoments, &GaussianParameters::rotation, ADAM::kRotation},
};

constexpr struct MomentTensor {
  StorageTensor moments, exponents;
  MomentGroup group;
} kMomentTensors[] = {
    {kXyzMoments, kXyzExponents, MomentGroup::Xyz},
    {kShRest, kShExponents, MomentGroup::Sh},
    {kOpacityMoments, kOpacityExponents, MomentGroup::Opacity},
    {kScaleMoments, kScaleExponents, MomentGroup::Scale},
    {kRotationMoments, kRotationExponents, MomentGroup::Rotation},
};

constexpr StorageTensor kStatisticTensors[] = {kDensity, kFreqStats, kProbeCount, kProbeLossgrad, kProbeSlot};

int64_t storageCapacity(int64_t gaussian_count)
{
  return (gaussian_count + 127) & ~int64_t{127};
}

int64_t exponentBytes(int64_t gaussian_count)
{
  return ADAM::main_groups::recordOffset(wholeExponentBlocks(gaussian_count));
}

int64_t storageRows(StorageTensor slot, int64_t gaussian_count)
{
  const bool main_exponents = slot == kXyzExponents || slot == kOpacityExponents || slot == kScaleExponents ||
      slot == kRotationExponents;
  return main_exponents ? exponentBytes(gaussian_count) : gaussian_count;
}

void bindStorageViews(const StorageTensors& tensors, const std::vector<StorageView>& bindings, int64_t live,
    int64_t probe_slots_used)
{
  for (const auto& [view, slot] : bindings) {
    const auto& tensor = tensors[slot];
    auto size = tensor.sizes();
    size[0] = storageRows(slot, probeSlotIndexed(slot) ? std::max(live, probe_slots_used) : live);
    view.set_(tensor.slice(0, 0, size[0]));
  }
}

struct StorageCopy {
  StorageTensor slot;
  int64_t rows, bytes;
  bool zero_tail;
};

std::vector<StorageCopy> planStorageGrowth(const StorageTensors& tensors, int64_t gaussian_count,
    int64_t probe_slots_used)
{
  std::vector<StorageCopy> plan;
  const auto add = [&](StorageTensor slot, int64_t gaussians, bool statistic = false) {
    plan.push_back({slot, storageRows(slot, gaussians), static_cast<int64_t>(tensors[slot].nbytes()),
        statistic || shRecords(slot)});
  };
  const auto whole_blocks = wholeExponentBlocks(gaussian_count);
  for (const auto& [slot, moments, field, adam_group] : kParameterTensors)
    add(slot, whole_blocks);
  for (const auto slot : kStatisticTensors)
    if (tensors[slot].defined())
      add(slot, probeSlotIndexed(slot) ? probe_slots_used : gaussian_count, true);
  for (const auto& [moments, exponents, group] : kMomentTensors) {
    add(moments, whole_blocks);
    add(exponents, whole_blocks);
  }
  std::stable_sort(plan.begin(), plan.end(),
      [](const StorageCopy& a, const StorageCopy& b) { return a.bytes > b.bytes; });
  return plan;
}

using Allocation = std::pair<std::vector<int64_t>, igs::ScalarType>;

struct TrainingStorageLayout {
  std::array<Allocation, kStorageTensorCount> tensors;
  TrainingStorageLayout(int64_t capacity, bool probes, RetainedStatistics statistics, bool dc_only)
  {
    tensors[kXyz] = {{capacity, 3}, kParamDtype};
    tensors[kDc] = {{capacity, 1, 3}, kParamDtype};
    tensors[kRest] = {{capacity, dc_only ? 0 : kShRestRows}, kShRestValueDtype};
    tensors[kOpacity] = {{capacity, 1}, kParamDtype};
    tensors[kScale] = {{capacity, 3}, kParamDtype};
    tensors[kRotation] = {{capacity, 4}, kParamDtype};
    if (statistics.densification)
      tensors[kDensity] = {{capacity, kDensificationStatsWords}, igs::kInt};
    if (statistics.structure)
      tensors[kFreqStats] = {{capacity, kFreqStatsWords}, igs::kInt};
    if (probes) {
      tensors[kProbeCount] = {{capacity, kProbeCells}, igs::kInt};
      tensors[kProbeLossgrad] = {{capacity, kProbeCells}, igs::kFloat};
      tensors[kProbeSlot] = {{capacity}, igs::kInt};
    }
    for (const auto& [slot, moments, field, adam_group] : kParameterTensors) {
      if (slot == kRest)
        continue;
      if (slot == kDc) {
        tensors[kShRest] = {{capacity, dc_only ? 1 : ADAM::sh_rest::kStateRows}, kAdamRgbDtype};
        tensors[kShExponents] = {{capacity, ADAM::sh_rest::kExponentRows}, kAdamExponentDtype};
      } else {
        tensors[moments] = {tensors[slot].first, kAdamElementDtype};
        tensors[moments + 1] = {{exponentBytes(capacity)}, kAdamExponentDtype};
      }
    }
    tensors[kOpacityMoments] = {{capacity, 1, 2}, igs::kFloat};
    tensors[kRotationMoments] = {{capacity, 4, 2}, igs::kFloat};
    tensors[kXyzMoments] = {{capacity, 3, 2}, igs::kFloat};
    tensors[kScaleMoments] = {{capacity, 3, 2}, igs::kFloat};
  }
};

int64_t growStorage(TrainingStorage& storage, int64_t old_capacity, int64_t need, int64_t gaussian_count,
    int64_t probe_slots_used)
{

  auto target = old_capacity + old_capacity / 2;
  if (storage.growth_target)
    target = std::max(std::min(target, storage.growth_target), old_capacity + old_capacity / 16);
  const auto new_capacity = storageCapacity(std::max(target, need));
  const auto plan = planStorageGrowth(storage.tensors, gaussian_count, probe_slots_used);
  for (const auto& binding : storage.bindings)
    binding.view.set_();
  storage.adam.invalidateGaussians();
  for (const auto& [slot, rows, bytes, zero_tail] : plan) {
    const auto source = storage.tensors[slot];
    auto shape = source.sizes();
    shape[0] = shape[0] * new_capacity / old_capacity;
    const auto destination = probeSlotIndexed(slot) ? probeBuffer(shape, source.options())
                                                    : igs::empty(shape, source.options());
    storage.tensors[slot] = destination;
    CopyStorageRangeCUDA(source, destination, rows, zero_tail);
  }
  bindStorageViews(storage.tensors, storage.bindings, gaussian_count, probe_slots_used);
  return new_capacity;
}

void rebindGaussians(TrainingStorage& storage, int64_t live, int64_t probe_slots_used)
{
  bindStorageViews(storage.tensors, storage.bindings, live, probe_slots_used);
  storage.adam.invalidateGaussians();
}

TrainingGaussians trainingGaussians(TrainingStorage& storage)
{
  return {storage, storage.raster_bindings, storage.adam, storage.gaussian_count, storage.probes};
}

std::vector<igs::Tensor> momentTensors(const StorageTensors& tensors, int64_t gaussian_count)
{
  std::vector<igs::Tensor> views;
  for (const auto& [moments, exponents, group] : kMomentTensors)
    views.push_back(tensors[moments].slice(0, 0, wholeExponentBlocks(gaussian_count)));
  return views;
}

GatherRequest historyGatherRequest(TrainingStorage& storage, RetainedStatistics retain, int64_t coefficients,
    int64_t iteration)
{
  return {.structure = retain.structure, .densification = retain.densification,
          .adam_coefficients = coefficients,
          .parameter_coefficients = coefficients, .moment_reset = false,
          .rounding_step = static_cast<unsigned int>(iteration)};
}

void rebindDensityGaussians(TrainingStorage& storage, int64_t live)
{
  rebindGaussians(storage, live, storage.probe_slots_used);
  storage.gaussian_count = live;
}

using Bounds = std::pair<std::vector<double>, std::vector<double>>;

Bounds initialBounds(int64_t count, const float* points)
{
  std::vector<double> low(points, points + 3), high = low;
  for (int64_t i = 0; i < count * 3; ++i) {
    low[i%3] = std::min(low[i%3], (double)points[i]);
    high[i%3] = std::max(high[i%3], (double)points[i]);
  }
  return {low, high};
}

void appendBoxGaussians(TrainingStorage& storage, const float* points, bool probes)
{
  constexpr int64_t kBoxGrid = 16;
  constexpr double kBoxOpacity = 0.05;
  auto& gaussian_count = storage.gaussian_count;
  auto& capacity = storage.capacity;
  auto& probe_slots_used = storage.probe_slots_used;
  const auto [low, high] = initialBounds(gaussian_count, points);
  const auto added = bboxFaceCells(kBoxGrid);
  const auto live = gaussian_count + added;
  if (live > capacity)
    capacity = growStorage(storage, capacity, live, gaussian_count, probe_slots_used);
  auto& tensors = storage.tensors;
  AppendBboxFacesCUDA(tensors[kXyz], tensors[kDc], tensors[kRest], tensors[kScale], tensors[kRotation],
      tensors[kOpacity],
                           gaussian_count, low, high, kBoxGrid, kBoxOpacity);
  auto cleared = momentTensors(tensors, live);
  for (const auto slot : {kFreqStats, kDensity})
    if (tensors[slot].defined())
      cleared.push_back(tensors[slot].slice(0, gaussian_count, live));
  ZeroTensorsCUDA(cleared);
  if (probes) {
    auto slots = storage.tensors[kProbeSlot].slice(0, gaussian_count, live);
    AssignProbeSlotsCUDA(slots, probe_slots_used);
    probe_slots_used += added;
  }
  rebindGaussians(storage, live, probe_slots_used);
  gaussian_count = live;
}

void addInitialGaussians(TrainingStorage& storage, int degree, bool sample_bbox_faces, const float* points)
{

  const auto coefficients = shRestCoefficients(degree);
  if (sample_bbox_faces)
    appendBoxGaussians(storage, points, storage.probes);
  const RetainedStatistics statistics{.structure = storage.tensors[kFreqStats].defined(),
                                      .densification = storage.tensors[kDensity].defined()};
  GatherInitialGaussiansCUDA(storage.gaussian_count, storage,
      historyGatherRequest(storage, statistics, coefficients, 0));
  rebindDensityGaussians(storage, storage.gaussian_count);
}

std::shared_ptr<TrainingStorage> createTrainingStorage(const GaussianParameters& model, const StorageSettings& settings,
    RetainedStatistics statistics, int64_t initial_capacity, const std::vector<double>& xyz_lr,
    const std::vector<double>& scaling_lr, const std::vector<double>& rotation_lr)
{
  const auto gaussian_count = model.xyz.size(0);
  const bool probes = statistics.structure && settings.probe_split_ratio_threshold > 0.0;
  // Dense starts only need headroom for the largest split before pruning.
  auto target = std::max(initial_capacity, gaussian_count + (gaussian_count + 1) / 2);
  if (settings.growth_target) target = std::min(target, settings.growth_target);
  const auto capacity = storageCapacity(std::max(target, gaussian_count));
  TrainingStorageLayout layout(capacity, probes, statistics, !model.sh_rest.numel());

  const auto& xyz = model.xyz;
  // Adam registration refers to the bindings inside this owner.
  auto owner = std::make_shared<TrainingStorage>();
  auto& storage = *owner;
  storage.opacity = model.opacity;
  storage.gaussian_count = gaussian_count;
  storage.capacity = capacity;
  storage.growth_target = settings.growth_target;
  storage.probe_slots_used = gaussian_count;
  storage.probes = probes;
  auto& tensors = storage.tensors;
  auto& raster = storage.raster_bindings;
  raster.parameters = model;
  const auto allocate = [&](StorageTensor slot, bool zero) {
    const auto& [shape, dtype] = layout.tensors[slot];
    const auto options = xyz.options().dtype(dtype);
    if (probeSlotIndexed(slot)) return probeBuffer(shape, options);
    return zero ? igs::zeros(shape, options) : igs::empty(shape, options);
  };
  for (const auto& [slot, moments, field, adam_group] : kParameterTensors) {
    const auto& parameter = model.*field;
    const auto& tensor = tensors[slot] = allocate(slot, slot != kRest);
    const auto view = tensor.slice(0, 0, gaussian_count);
    if (slot == kRest)
      CopyStorageRangeCUDA(parameter, tensor, wholeExponentBlocks(gaussian_count), true);
    else
      view.copy_(parameter);
    parameter.set_(view);
    storage.bindings.push_back({parameter, slot});
  }

  const std::array statistic_views{&raster.statistics.densification_statistics, &raster.statistics.freq_stats,
    &raster.statistics.probe_count, &raster.statistics.probe_lossgrad_sum, &raster.statistics.probe_slot};
  std::vector<igs::Tensor> zero_tensors;
  std::vector<StorageView> statistics_bindings;
  for (const auto slot : kStatisticTensors) {
    if (slot == kProbeSlot || layout.tensors[slot].first.empty())
      continue;
    tensors[slot] = allocate(slot, false);
    zero_tensors.push_back(tensors[slot]);
    auto& view = *statistic_views[slot - kDensity];
    view = tensors[slot].slice(0, 0, gaussian_count).detach();
    statistics_bindings.push_back({view, slot});
  }
  ZeroTensorsCUDA(zero_tensors);
  if (probes) {
    auto& slots = tensors[kProbeSlot] = allocate(kProbeSlot, true);
    auto live = slots.slice(0, 0, gaussian_count);
    igs::arange_out(live, gaussian_count);
    auto& view = raster.statistics.probe_slot = live.detach();
    statistics_bindings.push_back({view, kProbeSlot});
  }
  storage.empty_indices = igs::empty({0}, xyz.options().dtype(igs::kLong));

  for (const auto& moment : kMomentTensors) {
    tensors[moment.moments] = allocate(moment.moments, true);
    tensors[moment.exponents] = allocate(moment.exponents, true);
  }

  auto& main = raster.adam;
  auto& adam = storage.adam;
  adam.beta1 = settings.adam_beta1;
  adam.beta2 = settings.adam_beta2;
  adam.eps = settings.adam_eps;
  adam.bindLearningRates(xyz_lr, settings.feature_lr, settings.feature_rest_lr,
                           settings.opacity_lr, scaling_lr, rotation_lr);
  for (const auto slot : {kXyz, kDc, kOpacity, kScale, kRotation, kRest}) {
    const auto& parameter = kParameterTensors[slot];
    const auto group = parameter.adam_group;
    const auto& tensor = model.*parameter.field;
    const auto bind = [&](StorageTensor state) {
      auto view = tensors[state].slice(0, 0, storageRows(state, gaussian_count)).detach();
      storage.bindings.push_back({view, state});
      return view;
    };
    auto moments = bind(parameter.moments);
    auto exponents = bind(static_cast<StorageTensor>(parameter.moments + 1));
    if (slot == kRest) {
      raster.sh = {tensor, moments, exponents};
      continue;
    }
    main.parameters[group] = tensor;
    main.moments[group] = moments;
    main.exponents[group] = exponents;
  }
  storage.bindings.insert(storage.bindings.end(), statistics_bindings.begin(), statistics_bindings.end());
  return owner;
}

}
