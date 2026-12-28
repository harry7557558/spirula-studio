#include "NativeBuffer.h"
// Modified for Spirula Studio: native CUDA storage and execution.
#include "training/training.h"
#include <algorithm>
#include <chrono>
#include <limits>
#include <set>
#include <utility>
#include "common/cuda.h"
#include "tensors.h"
#include "rasterizer/rasterizer.h"
#include "training/densification/statistics_kernels.h"


namespace instantgs {

struct TrainingPixelLayout {
  // The last axis holds two vertically adjacent pixels, with padding for an odd height.
  TrainingPixelLayout(int64_t batch, int64_t height, int64_t width)
      : shape{batch, NUM_CHANNELS, pixel2Rows(height), width, 2}, size(batch * NUM_CHANNELS * shape[2] * width * 2) {}

  std::array<int64_t, 5> shape;
  int64_t size;
};

TrainingPixels makeTrainingPixelViews(
    const igs::Tensor& color, const igs::Tensor& gradient, const TrainingPixelLayout& layout)
{
  const auto& [shape, size] = layout;
  const auto batch = shape[0];
  const auto packed_view = [&](const igs::Tensor& pixels) { return pixels.slice(0, 0, size).view(shape); };
  const auto raster_view = [batch](const igs::Tensor& packed) { return batch == 1 ? packed.select(0, 0) : packed; };
  auto color_px2 = packed_view(color);
  auto derivative = packed_view(gradient);
  return {raster_view(color_px2), color_px2, raster_view(derivative), derivative};
}

RasterBuffers::RasterBuffers(const igs::TensorOptions& options)
    : ForwardScratch(options),
      projected_grads(igs::empty({0}, options.dtype(igs::kFloat))),
      cov_buffer(igs::empty({0}, options.dtype(igs::kFloat))),
      color(igs::empty({0}, options.dtype(igs::kHalf))),
      gradient(igs::empty({0}, options.dtype(igs::kHalf))) {}

void RasterBuffers::reserve(const std::vector<CameraDraw>& draws, int64_t gaussian_count, bool freq_statistics)
{
  std::set<DrawShape> shapes;
  for (const auto& draw : draws) {
    const auto& [batch, height, width] = draw.shape;
    shapes.insert(draw.shape);
    shapes.insert({1, height, width});
  }
  int max_batch = 1;
  int64_t image_state_bytes = 0, pixel_elements = 0;
  for (const auto& [batch, height, width] : shapes) {
    max_batch = std::max(max_batch, batch);
    image_state_bytes = std::max(image_state_bytes,
        static_cast<int64_t>(CudaRasterizer::requiredImageStateBytes(batch, height, width)));
    pixel_elements = std::max(pixel_elements, TrainingPixelLayout(batch, height, width).size);
  }
  const auto max_splats = max_batch * gaussian_count;
  const auto geometry_bytes = CudaRasterizer::requiredGeometryStateBytes(static_cast<size_t>(max_splats));
  const auto projected_grads_size = projected_grads::atomicFloats(max_batch, static_cast<int>(gaussian_count));
  ReserveStateBufferCUDA(geom, static_cast<int64_t>(geometry_bytes), "geometry");
  ReserveStateBufferCUDA(projected_grads, static_cast<int64_t>(projected_grads_size), "projected gradients");
  ReserveStateBufferCUDA(img, image_state_bytes, "image");
  if (freq_statistics)
    ReserveStateBufferCUDA(cov_buffer, kCov2DDepthFloats * max_splats, "covariance and depth");
  for (auto* pixels : {&color, &gradient})
    if (pixels->numel() < pixel_elements)
      *pixels = pixels->new_empty({pixel_elements});
}

const TrainingPixels& RasterBuffers::pixels(const DrawShape& shape)
{
  auto found = views.find(shape);
  if (found == views.end()) {
    const auto& [batch, height, width] = shape;
    found = views.emplace(shape, makeTrainingPixelViews(color, gradient, {batch, height, width})).first;
  }
  return found->second;
}

uint32_t freqTransmittanceGate(double threshold)
{
  const float scaled = static_cast<float>(threshold) * kHalfColorScale;
  const __half rounded = __float2half(scaled);
  uint16_t bits = __half_as_ushort(rounded);
  if (__half2float(rounded) > scaled)
    bits -= 1u;
  return static_cast<uint32_t>(bits) | (static_cast<uint32_t>(bits) << 16);
}

TrainingState::TrainingState(const TrainingInputs& inputs, const TrainingGaussians& gaussians,
    std::shared_ptr<const EmaSchedule> tail)
    : buffers(inputs.background.options()), storage_owner(inputs.storage), storage(*storage_owner),
      parameters(gaussians.model.parameters), statistics(gaussians.model.statistics),
      freq_settings(inputs.freq), probes(gaussians.probes), density_settings(inputs.schedule.density),
      sh_adam(gaussians.model.sh), adam_tensors(gaussians.model.adam), adam(gaussians.adam),
      scene_args{parameters.xyz, parameters.opacity, parameters.scaling, parameters.rotation, parameters.dc,
                 parameters.sh_rest, inputs.background, inputs.compact_box_mult, buffers.geom,
                 buffers.binning, buffers.img, buffers.sample, buffers.projected_grads, buffers.cov_buffer},
      loss(inputs.loss), downscaled_release_iteration(inputs.schedule.density_plan.downscaled_release_iteration),
      tail(std::move(tail)), sh_degree(inputs.sh_degree), final_sh_degree(inputs.schedule.settings.steps.back().sh_degree),
      execution(static_cast<float>(inputs.extent), freqTransmittanceGate(inputs.freq_transmittance_threshold))
{
  SS_IGS_CHECK(inputs.background.is_contiguous(), "background must be contiguous, got strides ",
              "non-contiguous");
  SetPairOverflowReplayEnabledCUDA(execution, true);
}

std::optional<CompiledDensityEvent> DensityPlan::event(int64_t iteration, int sh_degree, const DensitySettings& settings) const
{
  const auto& plan = steps[iteration];
  if (!plan.scheduled)
    return {};
  return CompiledDensityEvent{
      .iteration = iteration, .plan = plan, .retained_statistics = {
          .structure = iteration < settings.structure_stats_until_iter,
          .densification = iteration < settings.densification_stats_until_iter,},
      .sh_rest_coefficients = shRestCoefficients(sh_degree),
      .release_optimizer_prune_workspace = iteration == last_optimizer_prune};
}

}
