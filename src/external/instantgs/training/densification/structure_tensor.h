// Modified for Spirula Studio: native CUDA buffers.
#pragma once
#include "scene.h"
#include <unordered_map>

namespace instantgs {

struct StructureCameraGroups {
	struct ImageStack {
		igs::Tensor images;
		std::vector<int64_t> image_indices;
		std::vector<size_t> cameras;
		igs::Tensor output;
	};
	std::vector<ImageStack> image_stacks;
};

StructureCameraGroups groupStructureCameras(const std::vector<CameraDraw>& draws,
	const std::vector<Camera>& cameras, const IterationSettingsTable& settings);
using StructureTensorCache = std::unordered_map<size_t, igs::Tensor>;
StructureTensorCache computeStructureTensors(const StructureCameraGroups& groups);

}
