#include "NativeBuffer.h"
// Modified for Spirula Studio: native CUDA storage and execution.
#include "training/densification/structure_tensor.h"
#include "training/densification/structure_kernels.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <map>

namespace STRUCTURE_TENSOR
{

static igs::Tensor GaussianWeightsCUDA(const int64_t kernel_size, const double sigma)
{
	const int radius = blurRadius((int)kernel_size);
	std::vector<float> host_weights((size_t)kernel_size);
	double sum = 0.0;
	for (int k = -radius; k <= radius; ++k)
	{
		const double v = std::exp(-(double)(k * k) / (2.0 * sigma * sigma));
		host_weights[(size_t)(k + radius)] = (float)v;
		sum += v;
	}
	for (int i = 0; i < kernel_size; ++i)
		host_weights[(size_t)i] = (float)((double)host_weights[(size_t)i] / sum);

	auto weights = igs::empty({kernel_size}, igs::TensorOptions().dtype(igs::kFloat));
	SS_IGS_CUDA(cudaMemcpyAsync(weights.data_ptr<float>(), host_weights.data(), sizeof(float) * (size_t)kernel_size,
		cudaMemcpyHostToDevice, cudaStreamDefaultPtr()));
	return weights;
}

static igs::Tensor GaussianBlurCUDA(const igs::Tensor &image, const igs::Tensor &weights)
{
	const int H = (int)image.size(2);
	const int W = (int)image.size(3);
	const int radius = blurRadius((int)weights.size(0));
	auto out = igs::empty_like(image);
	const int planes = static_cast<int>(image.size(0) * image.size(1));
	launchGaussianBlur(image.data_ptr<float>(), weights.data_ptr<float>(), out.data_ptr<float>(),
		H, W, planes, radius, cudaStreamDefaultPtr());
	return out;
}

static igs::Tensor DownsampleBlurCUDA(const igs::Tensor &image, const igs::Tensor &weights, const int out_h,
	const int out_w, const float* max_trace)
{
	const int B = (int)image.size(0), C = (int)image.size(1);
	const int in_h = (int)image.size(2), in_w = (int)image.size(3);
	const int radius = blurRadius((int)weights.size(0));
	auto out = igs::empty({B, C, out_h, out_w}, image.options());
	launchDownsampleBlur(image.data_ptr<float>(), weights.data_ptr<float>(), out.data_ptr<float>(),
		max_trace, B * C, in_h, in_w, out_h, out_w, radius, cudaStreamDefaultPtr());
	return out;
}

static igs::Tensor BandDownsampleBlurCUDA(const igs::Tensor &current, const igs::Tensor &next,
	const igs::Tensor &weights, const int out_h, const int out_w, const bool upsampled)
{
	const int radius = blurRadius((int)weights.size(0));
	const int B = (int)current.size(0), C = (int)current.size(1);
	const int in_h = (int)current.size(2), in_w = (int)current.size(3);
	auto out = igs::empty({B, 1, out_h, out_w}, current.options());
	launchBandBlur(current.data_ptr<float>(), next.data_ptr<float>(), weights.data_ptr<float>(), out.data_ptr<float>(),
		B, C, in_h, in_w, (int)next.size(2), (int)next.size(3), out_h, out_w, radius, upsampled,
		cudaStreamDefaultPtr());
	return out;
}

struct BlurInput { int64_t height, width; igs::Tensor weights; };
struct BandInput { bool upsampled; BlurInput smooth, response; };

struct BaseLevel { igs::Tensor tensor, presmooth, max_trace; };

static BaseLevel StructureTensorCUDA(
	const igs::Tensor &image, const igs::Tensor &image_indices, const igs::Tensor &weights)
{
	const int B = (int)image_indices.size(0), H = (int)image.size(2), W = (int)image.size(3);
	auto out = igs::empty({B, 3, H, W}, weights.options());
	auto smooth = igs::empty({B, 3, H, W}, weights.options());
	auto max_vals = igs::empty({B}, weights.options());
	const int blocks_per_image = structureBlocksPerImage(H, W);
	auto partial = igs::empty({B, blocks_per_image}, weights.options());
	launchStructureTensor(image.data_ptr<uint8_t>(), image_indices.data_ptr<int64_t>(), weights.data_ptr<float>(),
		out.data_ptr<float>(), smooth.data_ptr<float>(), partial.data_ptr<float>(), max_vals.data_ptr<float>(),
		B, H, W, blocks_per_image, cudaStreamDefaultPtr());
	return {out, smooth, max_vals};
}

// Blends four levels of structure tensors, weighted by their band responses, into out [B,H,W]: sqrt(lambda_max), FP16.
static void MultiscaleCUDA(const igs::Tensor& images, const igs::Tensor& image_indices,
	const igs::Tensor& base_weights, const std::array<BlurInput, kStructureLevels>& integration,
	const std::array<BandInput, kStructureBands>& bands, const std::array<float, kStructureLevels>& wavelength_sq_inv,
	const igs::Tensor& out)
{
	const auto [base_st, base_presmooth, max_trace] = StructureTensorCUDA(images, image_indices, base_weights);
	std::array<igs::Tensor, kStructureLevels> st_low;
	for (size_t i = 0; i < integration.size(); ++i)
	{
		const auto& [height, width, weights] = integration[i];
		st_low[i] = DownsampleBlurCUDA(base_st, weights, height, width, max_trace.data_ptr<float>());
	}
	std::array<igs::Tensor, kStructureBands> band_low;
	auto current = base_presmooth;
	for (size_t i = 0; i < bands.size(); ++i)
	{
		const auto& [upsampled, smooth, band] = bands[i];
		const auto& [smooth_h, smooth_w, smooth_weights] = smooth;
		const auto& [band_h, band_w, band_weights] = band;
		auto next = upsampled
			? DownsampleBlurCUDA(current, smooth_weights, smooth_h, smooth_w, nullptr)
			: GaussianBlurCUDA(current, smooth_weights);
		band_low[i] = BandDownsampleBlurCUDA(current, next, band_weights, band_h, band_w, upsampled);
		current = std::move(next);
	}
	const int B = (int)image_indices.size(0), oh = (int)images.size(2), ow = (int)images.size(3);
	const auto level = [](const igs::Tensor& tensor) -> StructureLevel {
		return {tensor.data_ptr<float>(), (int)tensor.size(2), (int)tensor.size(3)};
	};
	launchMultiscaleAccumulate(images.data_ptr<uint8_t>(), image_indices.data_ptr<int64_t>(),
		base_presmooth.data_ptr<float>(),
		reinterpret_cast<__half*>(out.data_ptr<igs::Half>()), B, oh, ow,
		{level(st_low[0]), level(st_low[1]), level(st_low[2]), level(st_low[3])},
		{level(band_low[0]), level(band_low[1]), level(band_low[2])},
		wavelength_sq_inv, cudaStreamDefaultPtr());
}

}

namespace instantgs {

using STRUCTURE_TENSOR::BandInput;
using STRUCTURE_TENSOR::BlurInput;
using STRUCTURE_TENSOR::kStructureBands;
using STRUCTURE_TENSOR::kStructureLevels;

constexpr std::array kScales{1.0, 1.5, 2.25, 3.375};
static_assert(kScales.size() == kStructureLevels);
constexpr double kSupportSigma = 4.0;

int64_t blurKernelSize(int64_t height, int64_t width, double sigma)
{
	return std::min({static_cast<int64_t>(2 * kSupportSigma * sigma + 1) | 1, (height - 1) * 2 - 1,
		(width - 1) * 2 - 1});
}

struct StructureBlurPlan {
	igs::Tensor base;
	std::array<BlurInput, kStructureLevels> integration;
	std::array<BandInput, kStructureBands> bands;
	std::array<float, kStructureLevels> wavelength_sq_inv;
};

using BlurWeights = std::map<std::pair<int64_t, double>, igs::Tensor>;

StructureBlurPlan structureBlurPlan(int64_t height, int64_t width, BlurWeights& cache)
{
	SS_IGS_CHECK(height <= std::numeric_limits<int>::max() / 3 / std::max<int64_t>(width, 1),
		"structure tensor image must be at most ", std::numeric_limits<int>::max() / 3, " px, got ", height, "x", width);
	const auto weights = [&](int64_t size, double sigma) {
		auto [entry, inserted] = cache.try_emplace({size, sigma});
		if (inserted)
			entry->second = STRUCTURE_TENSOR::GaussianWeightsCUDA(size, sigma);
		return entry->second;
	};
	const auto blur = [&](int64_t h, int64_t w, double sigma) -> BlurInput {
		return {h, w, weights(blurKernelSize(h, w, sigma), sigma)};
	};
	const auto downsampled = [&](double sigma, const char* stage) {
		const auto scale = std::min({static_cast<int64_t>(sigma), height / 4, width / 4});
		SS_IGS_CHECK(scale > 1, stage, " image must be at least 8x8 px, got ", height, "x", width);
		const auto h = height / scale, w = width / scale;
		return blur(h, w, sigma / (static_cast<double>(height) / h));
	};
	StructureBlurPlan plan;
	plan.base = weights(2 * STRUCTURE_TENSOR::kBaseRadius + 1, 1.0);
	for (size_t i = 0; i < kScales.size(); ++i)
		plan.integration[i] = downsampled(kScales[i] * 3.0, "downsampled integration blur");
	for (size_t i = 1; i < kScales.size(); ++i)
	{
		const auto scale = kScales[i], prev = kScales[i - 1];
		const auto sigma = std::sqrt(std::max(1e-6, scale * scale - prev * prev));
		const bool upsampled = i + 1 == kScales.size();
		auto smooth = upsampled ? downsampled(sigma, "downsampled blur") : blur(height, width, sigma);
		auto response = downsampled(scale * 2.0, "fused band response");
		// Fixed-radius kernels require a full coefficient array even on tiny images.
		const auto pad = [](igs::Tensor& taps, int64_t size) {
			if (taps.size(0) >= size) return;
			auto padded = igs::zeros({size}, taps.options());
			padded.narrow(0, (size - taps.size(0))/2, taps.size(0)).copy_(taps);
			taps = std::move(padded);
		};
		pad(smooth.weights, upsampled ? 11 : i == 1 ? 9 : 15);
		pad(response.weights, 2 * STRUCTURE_TENSOR::kFirstBandRadius + 1);
		const auto taps = response.weights.size(0);
		SS_IGS_CHECK(taps == 2 * STRUCTURE_TENSOR::kFirstBandRadius + 1
				|| taps == 2 * STRUCTURE_TENSOR::kSecondBandRadius + 1,
			"structure tensor band ", i, " taps must be ", 2 * STRUCTURE_TENSOR::kFirstBandRadius + 1, " or ",
			2 * STRUCTURE_TENSOR::kSecondBandRadius + 1, ", got ", taps, " for an image of ", height, "x", width, " px");
		plan.bands[i - 1] = {upsampled, std::move(smooth), std::move(response)};
	}
	for (size_t i = 0; i < kScales.size(); ++i)
		plan.wavelength_sq_inv[i] = std::pow(1.0 / kScales[i], 2);
	return plan;
}

StructureCameraGroups groupStructureCameras(const std::vector<CameraDraw>& draws,
	const std::vector<Camera>& cameras, const IterationSettingsTable& settings)
{
	using ImageStackCameras = std::pair<igs::Tensor, std::map<int64_t, size_t>>;
	std::unordered_map<const void*, size_t> indices;
	std::vector<ImageStackCameras> image_stacks;
	for (const auto& draw : draws)
	{
		if (!settings.steps[draw.iteration].collect_frequency_stats)
			continue;
		for (size_t camera : draw.cameras)
		{
			const auto& [image_stack, image_index] = cameras.at(camera).image_stack_index;
			auto [index, fresh] = indices.try_emplace(image_stack.identity(), image_stacks.size());
			if (fresh)
				image_stacks.emplace_back(image_stack, std::map<int64_t, size_t>());
			image_stacks[index->second].second.try_emplace(image_index, camera);
		}
	}
	StructureCameraGroups groups;
	for (const auto& [image_stack, image_indices] : image_stacks)
	{
		std::vector<int64_t> order;
		std::vector<size_t> selected;
		for (const auto& [image_index, camera] : image_indices)
		{
			order.push_back(image_index);
			selected.push_back(camera);
		}
		auto output = igs::empty({static_cast<int64_t>(order.size()), image_stack.size(2), image_stack.size(3)},
			image_stack.options().dtype(igs::kHalf));
		groups.image_stacks.push_back({image_stack, std::move(order), std::move(selected), std::move(output)});
	}
	return groups;
}

StructureTensorCache computeStructureTensors(const StructureCameraGroups& groups)
{

	BlurWeights weights;
	std::map<std::pair<int64_t, int64_t>, StructureBlurPlan> plans;
	StructureTensorCache cache;
	for (const auto& [images, image_indices, cameras, output] : groups.image_stacks)
	{
		const auto shape = std::make_pair(images.size(2), images.size(3));
		auto [entry, inserted] = plans.try_emplace(shape);
		if (inserted)
			entry->second = structureBlurPlan(shape.first, shape.second, weights);
		const auto& plan = entry->second;
		auto indices = igs::tensor(image_indices, igs::TensorOptions().dtype(igs::kLong));
		const int64_t chunk = std::max<int64_t>(1, 5'000'000 / (shape.first * shape.second));
		for (int64_t start = 0; start < indices.numel(); start += chunk)
		{
			const int64_t stop = std::min(start + chunk, indices.numel());
			STRUCTURE_TENSOR::MultiscaleCUDA(images, indices.slice(0, start, stop), plan.base, plan.integration,
				plan.bands, plan.wavelength_sq_inv, output.slice(0, start, stop));
		}
		for (size_t i = 0; i < cameras.size(); ++i)
			cache.emplace(cameras[i], output.select(0, i));
	}
	return cache;
}

}
