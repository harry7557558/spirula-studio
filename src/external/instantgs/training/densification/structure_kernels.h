#pragma once
#include <array>
#include <cstdint>
#include <cuda_fp16.h>
#include <cuda_runtime_api.h>

namespace STRUCTURE_TENSOR
{

constexpr int kStructureLevels = 4;
constexpr int kStructureBands = kStructureLevels - 1;
constexpr int kBaseRadius = 4;
constexpr int kFirstBandRadius = 4;
constexpr int kSecondBandRadius = 5;

template<typename Integer>
constexpr Integer blurRadius(Integer kernel_size) { return kernel_size / 2; }

struct StructureLevel {
	const float* values;
	int height, width;
};

void launchGaussianBlur(const float* image, const float* weights, float* out,
	int H, int W, int planes, int radius, cudaStream_t stream);
void launchDownsampleBlur(const float* image, const float* weights, float* out, const float* max_trace,
	int planes, int in_h, int in_w, int out_h, int out_w, int radius, cudaStream_t stream);
void launchBandBlur(const float* current, const float* next, const float* weights, float* out,
	int B, int C, int in_h, int in_w, int next_h, int next_w, int out_h, int out_w, int radius,
	bool upsampled, cudaStream_t stream);
int structureBlocksPerImage(int H, int W);
void launchStructureTensor(const uint8_t* image, const int64_t* image_indices, const float* weights, float* out,
	float* smooth, float* partial, float* max_vals, int B, int H, int W, int blocks_per_image, cudaStream_t stream);
void launchMultiscaleAccumulate(const uint8_t* image, const int64_t* image_indices, const float* smooth, __half* out,
	int B, int oh, int ow, const std::array<StructureLevel, kStructureLevels>& tensor,
	const std::array<StructureLevel, kStructureBands>& band,
	const std::array<float, kStructureLevels>& wavelength_sq_inv, cudaStream_t stream);

}
