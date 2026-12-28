// Modified for Spirula Studio. See README.md for the integration and upstream revision.
#pragma once
#include <cuda_fp16.h>
#include "common/formats.h"
namespace launch_graph { class List; }
struct Mean2DConicOpacity;
// Each Gaussian's frequency statistics pack camera counts and the split grid shape into int32 words.
struct __align__(4) FreqStats { unsigned short accum_view_count, eta_high_count, eta_low_count, split_k[3]; };
constexpr int kFreqStatsWords = sizeof(FreqStats) / sizeof(int);
constexpr int kSplitKMax = 0xffff;
struct __align__(4) ProbeCount { unsigned short seen, high; };
constexpr int kFreqMaxViews = 4;
constexpr int kMaxFreqChunks = (kMaxBatchViews + kFreqMaxViews - 1) / kFreqMaxViews;
constexpr int kProbeAxisCells = 3;
constexpr int kProbePlaneCells = kProbeAxisCells * kProbeAxisCells;
constexpr int kProbeCells = kProbePlaneCells * kProbeAxisCells;

constexpr int probeCellX(int index) { return index / kProbePlaneCells; }
constexpr int probeCellY(int index) { return (index / kProbeAxisCells) % kProbeAxisCells; }
constexpr int probeCellZ(int index) { return index % kProbeAxisCells; }

template <typename Integer>
constexpr Integer freqChunkSize(Integer remaining) {
	return remaining < kFreqMaxViews ? remaining : kFreqMaxViews;
}

struct FreqCameraArgs
{
    float batch_scale;
    ProjectionRows rows;
	const __half* st_map[kFreqMaxViews];   // dominant frequency sqrt(lambda_max) of the structure tensor
	const float* R_view[kFreqMaxViews];
	const __half2* dL_dpixels_px2[kFreqMaxViews];
	unsigned int seed_hash[2][kFreqMaxViews];
	int st_H[kFreqMaxViews], st_W[kFreqMaxViews];
	float2 centres[kFreqMaxViews];
	const float* xyz;
	const float* view[kFreqMaxViews];
	float coeffs[kFreqMaxViews][8];
	float tan_fovx[kFreqMaxViews], tan_fovy[kFreqMaxViews];
};

namespace STATISTICS
{
void updateFreqStats(
	int B, int n_points, const unsigned int* visibility_filter_bits, const float* cov2D_depth,
	const Mean2DConicOpacity* means2D_conic_opacity, const float* opacity_raw, const float* scaling_raw,
	const float* rotation_raw, const float* dL_dmean2D_conic_color,
	const FreqCameraArgs& cams, float freq_opacity_threshold, float freq_grad_threshold,
	FreqStats* freq_stats, bool probes, ProbeCount* probe_count, float* probe_lossgrad_sum,
	float probe_radius, const int* probe_slot, float eta_high_threshold, float eta_low_threshold,
	launch_graph::List& record);
void loadFreqStatsKernels(int B, bool probes);

}
