// Modified for Spirula Studio: native CUDA storage and execution.
#pragma once
#include "NativeBuffer.h"
#include <tuple>
#include <utility>
#include <vector>

namespace instantgs {

using ImageStackIndex = std::pair<igs::Tensor, int64_t>;

struct Camera {
  int64_t uid;
  int image_height, image_width;
  igs::Tensor world_view_transform, camera_center, view_rotation;
  float tanfovx, tanfovy;
  ImageStackIndex image_stack_index;
  igs::Tensor target;
};

struct ForwardSettings {
  igs::Tensor background;
  float compact_box_mult;
};

struct ForwardScratch {
  igs::Tensor geom, binning, img, sample;

  explicit ForwardScratch(const igs::TensorOptions& options)
      : geom(igs::empty({0}, options.dtype(igs::kByte))),
        binning(igs::empty({0}, options.dtype(igs::kByte))),
        img(igs::empty({0}, options.dtype(igs::kByte))),
        sample(igs::empty({0}, options.dtype(igs::kByte))) {}
};

struct ActiveShDegree {
  int value = 0;
};

struct GaussianParameters {
  igs::Tensor xyz, opacity, scaling, rotation, dc, sh_rest;
};

struct IterationSettings {
  int batch_size;
  bool collect_frequency_stats, collect_densification_stats;
  double entropy_weight;
  bool use_sparse_adam;
  int sh_degree;
  float scale_reg;
};

struct IterationSettingsTable {
  std::vector<IterationSettings> steps;
};

using StackedCameraTransforms = std::pair<igs::Tensor, igs::Tensor>;

struct DrawShape {
  int batch, height, width;
  bool operator<(const DrawShape& other) const
  {
    return std::tie(batch, height, width) < std::tie(other.batch, other.height, other.width);
  }
};

struct CameraDraw {
  int64_t iteration;
  DrawShape shape;
  std::vector<size_t> cameras;
};

}
