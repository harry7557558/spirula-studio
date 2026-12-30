#include "NativeBuffer.h"
// Modified for Spirula Studio: native CUDA storage and execution.
#include "training/densification/statistics.h"
#include "training/densification/statistics_kernels.h"
#include "training/densification/densification.h"
#include "training/execution.h"
#include "common/cuda.h"
#include "rasterizer/rasterizer.h"

FreqSeedHash freqSeedHash(uint64_t seed)
{
	const auto low = static_cast<unsigned int>(seed);
	const auto high = static_cast<unsigned int>(seed >> 32);
	return {pcgHash(low), pcgHash(low ^ 0x9e3779b9u ^ pcgHash(high))};
}

void UpdateFreqStatsCUDA(TrainingCall& call, const instantgs::FreqCameras& cameras,
	const std::vector<float>& tanfovx, const std::vector<float>& tanfovy,
	const instantgs::FreqSettings& settings, const TrainingForwardStatistics& forward,
	const instantgs::GaussianParameters& parameters, const igs::Tensor& projected_grads,
	const igs::Tensor& pixel_gradient, const instantgs::TrainingStatistics& statistics, const bool probes, int total_views)
{

	const auto& [cov2D_depth, packed_conic_opacity, visibility_filter_bits] = forward;
	const auto& [maps, view_rotations, seed_hashes, centres] = cameras;
	const auto& [freq_opacity_threshold, freq_grad_threshold, eta_high_threshold, eta_low_threshold,
		probe_radius] = settings;
	const auto& [xyz, opacity_raw, scaling_raw, rotation_raw, dc, sh_rest] = parameters;
	const auto& [densification_stats, freq_stats, probe_count, probe_lossgrad_sum, probe_slot] = statistics;
	const int64_t B = visibility_filter_bits.size(0);
	launch_graph::List stats;
	const int64_t P = xyz.size(0);
	const unsigned int* const visibility_filter_bits_ptr =
		reinterpret_cast<const unsigned int*>(visibility_filter_bits.data_ptr<int>());
	const float* const cov2D_depth_ptr = cov2D_depth.data_ptr<float>();
	const Mean2DConicOpacity* const means2D_conic_opacity =
		reinterpret_cast<const Mean2DConicOpacity*>(packed_conic_opacity.data_ptr<float>());
	const float* const projected_grads_ptr = projected_grads.data_ptr<float>();
	const __half2* const grad_base = reinterpret_cast<const __half2*>(pixel_gradient.data_ptr<igs::Half>());
	const int64_t grad_stride = pixel_gradient.numel() / (2 * B);
	FreqCameraArgs cams[kMaxFreqChunks]{};
	for (int64_t b = 0; b < B; ++b)
	{
		const igs::Tensor &st_map = maps[b];
		FreqCameraArgs& chunk = cams[b / kFreqMaxViews];
		const int k = (int)(b % kFreqMaxViews);
		chunk.batch_scale = float(total_views) / B;
		chunk.st_map[k] = reinterpret_cast<const __half*>(st_map.data_ptr<igs::Half>());
		chunk.R_view[k] = view_rotations[b].data_ptr<float>();
		chunk.dL_dpixels_px2[k] = grad_base + b * grad_stride;
		chunk.seed_hash[0][k] = seed_hashes[b][0];
		chunk.seed_hash[1][k] = seed_hashes[b][1];
		chunk.st_H[k] = (int)st_map.size(-2);
		chunk.st_W[k] = (int)st_map.size(-1);
		chunk.centres[k] = centres[b];
		if (!call.draw->fisheye.empty()) {
			chunk.xyz = xyz.data_ptr<float>();
			chunk.view[k] = call.draw->viewmatrix.data_ptr<float>() + 16*b;
			for (int j = 0; j < 8; ++j) chunk.coeffs[k][j] = call.draw->fisheye[8*b+j];
		}
		chunk.tan_fovx[k] = tanfovx[b];
		chunk.tan_fovy[k] = tanfovy[b];
	}
	const float* const scaling = scaling_raw.data_ptr<float>();
	const float* const rotation = rotation_raw.data_ptr<float>();
	auto* const frequency_stats = reinterpret_cast<FreqStats*>(freq_stats.data_ptr<int>());
	auto* const probe_cells = probes ? reinterpret_cast<ProbeCount*>(probe_count.data_ptr<int>()) : nullptr;
	float* const probe_lossgrad = probes ? probe_lossgrad_sum.data_ptr<float>() : nullptr;
	const int* const slots = probes ? probe_slot.data_ptr<int>() : nullptr;
	for (int64_t first = 0; first < B; first += kFreqMaxViews)
	{
		auto& chunk = cams[first / kFreqMaxViews];
		chunk.rows = call.scene->rows;
		if (chunk.rows.slots) chunk.rows.slots += first * P;
		const auto offset = chunk.rows.slots ? 0 : first * P;
		STATISTICS::updateFreqStats((int)freqChunkSize(B - first), (int)P,
		visibility_filter_bits_ptr + first * visibility_filter_bits.size(1),
		cov2D_depth_ptr + offset * kCov2DDepthFloats, means2D_conic_opacity + offset,
			opacity_raw.data_ptr<STORAGE::Parameter>(), scaling, rotation,
			projected_grads_ptr + offset * projected_grads::kRecordFloats, chunk,
			(float)freq_opacity_threshold, (float)(freq_grad_threshold / total_views),
			frequency_stats, probes, probe_cells, probe_lossgrad,
			(float)probe_radius, slots, (float)eta_high_threshold, (float)eta_low_threshold, stats);
	}
	logTrainingStatistics(call, stats, {&visibility_filter_bits, &cov2D_depth, &packed_conic_opacity, &opacity_raw, &scaling_raw,
		&rotation_raw, &projected_grads, &freq_stats, &probe_count, &probe_lossgrad_sum, &pixel_gradient,
		&probe_slot}, {&maps, &view_rotations});
	launchStatistics(stats);
}
