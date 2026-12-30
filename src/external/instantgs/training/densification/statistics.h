// Modified for Spirula Studio: native CUDA storage and execution.
#pragma once
#include "NativeBuffer.h"
#include <array>
#include <cstdint>
#include <vector>

using FreqSeedHash = std::array<unsigned int, 2>;
FreqSeedHash freqSeedHash(uint64_t seed);

struct TrainingCall;

struct TrainingForwardStatistics;
namespace instantgs {
struct FreqCameras {
	std::vector<igs::Tensor> maps, view_rotations;
	std::vector<FreqSeedHash> seed_hashes;
	std::vector<float2> centres;
};
struct FreqSettings;
struct GaussianParameters;
struct TrainingStatistics;
}

void UpdateFreqStatsCUDA(TrainingCall& call, const instantgs::FreqCameras& cameras,
	const std::vector<float>& tanfovx, const std::vector<float>& tanfovy,
	const instantgs::FreqSettings& settings, const TrainingForwardStatistics& forward,
	const instantgs::GaussianParameters& parameters, const igs::Tensor& projected_grads,
	const igs::Tensor& pixel_gradient, const instantgs::TrainingStatistics& statistics, bool probes, int total_views);
