// Modified for Spirula Studio. See README.md for the integration and upstream revision.
#include "training/densification/densification_kernels.h"
#include "training/storage/storage.cuh"
#include "training/densification/statistics_kernels.h"
#include "training/adam.cuh"
#include "common/cuda.cuh"
#include "common/radix_sort.h"
#include <math_constants.h>
#include <algorithm>
#include <climits>
#include <cmath>
#include <stdexcept>
#include <cub/block/block_reduce.cuh>
#include <cub/block/block_scan.cuh>

constexpr int kDensityThreads = 256;
constexpr int kLongAxisSplitThreads = 128;
constexpr int kSplitPlanTotalsThreads = 1;

__device__ __forceinline__ void meanGradients(const DensificationStats& stats, float& grads, float& grads_abs)
{
	// Only reinforce residuals corroborated by gradients on separate steps.
	const float boost = stats.supported_steps >= 2 ? 1.f + (2.f / 8191.f) * stats.detail : 1.f;
	const float inv_den = boost * rcpApprox((float)stats.denom);
	grads = stats.denom != 0 ? stats.xyz_gradient_accum * inv_den : 0.0f;
	grads_abs = stats.denom != 0 ? stats.xyz_gradient_accum_abs * inv_den : 0.0f;
}
__device__ __forceinline__ float childOpacityLogit(const float parent_logit, const float scale)
{
	if (scale == 1.0f)
		return parent_logit;
	return logitApprox(sigmoidApprox(parent_logit) * scale);
}

__device__ float detailScore(const DensificationStats& s)
{
	return s.detail_hits >= 2 ? .0015f * (s.detail / 8191.f) : 0.f;
}

__device__ float majorLog(const float* scales, int i)
{
	const float* v = scales + 3*i;
	return fmaxf(v[0], fmaxf(v[1], v[2]));
}

template <bool OPACITY_GATE>
__global__ void __launch_bounds__(kDensityThreads) selectLongAxisParentsCUDA(
	const __grid_constant__ SelectLongAxisParentsArgs a)
{
	const int idx = (int)cg::this_grid().thread_rank();
	if (idx >= a.n_points)
		return;
	const DensificationStats stats = a.densification_stats[idx];
	float grads_abs, grads;
	meanGradients(stats, grads, grads_abs);
	const float r = fminf(1.0f,
		fmaxf(0.0f, divApprox(grads + a.score.ratio_epsilon, grads_abs + a.score.ratio_epsilon)));
	const float x = 1.0f - r;
	const float x2 = x * x, x4 = x2 * x2, x8 = x4 * x4;
	const float w = a.score.base + a.score.weight * ((x8 * x4) * (x2 * x));
	const float score = fabsf(grads_abs) * w;
	const float major = majorLog(a.log_scales, idx);
	bool oversized = major > a.split_log_scale && score >= .1f * a.grad_threshold;
	if (stats.screen_sigma > .025f && stats.supported_steps >= 2) {
		// Morton neighbours approximate the local geometric mean of the major axes.
		float sum = 0.f;
		int count = 0;
		for (int j = max(0, idx-4); j <= min(a.n_points-1, idx+4); ++j)
			if (j != idx) { sum += majorLog(a.log_scales, j); ++count; }
		oversized |= major > a.split_log_scale || (count >= 3 && major > sum / count + logf(3.f));
	}
	bool selected_pts_mask = (stats.supported_steps >= a.min_support && (oversized || score >= a.grad_threshold))
		|| detailScore(stats) > 0.f;
	if constexpr (OPACITY_GATE) {
		selected_pts_mask = selected_pts_mask
			&& sigmoidApprox(childOpacityLogit(a.opacity[idx], a.densify_child_opacity_scale)) >= a.prune_min_opacity;
	}
	a.densify_parent_mask[idx] = selected_pts_mask;
}

__global__ void __launch_bounds__(kDensityThreads) structureDensifySelectCUDA(
	const __grid_constant__ StructureDensifySelectArgs a)
{
	const int idx = (int)cg::this_grid().thread_rank();
	if (idx >= a.n_points) return;
	const DensificationStats stats = a.densification_stats[idx];
	float grads, grads_abs;
	meanGradients(stats, grads, grads_abs);
	const bool clone_grad_high = fabsf(grads) >= a.structure_grad_threshold;
	const bool abs_high = fabsf(grads_abs) >= a.structure_grad_abs_threshold;
	const bool ratio_grad_high = fabsf(grads) >= a.split_ratio_grad_threshold;
	const FreqStats freq = a.freq_stats[idx];
	const float accum_view_count = (float)freq.accum_view_count;
	const bool valid = accum_view_count > 0.0f;
	const float inv_count = rcpApprox(accum_view_count);
	const float high_ratio = valid ? (float)freq.eta_high_count * inv_count : 0.0f;
	const float low_ratio = valid ? (float)freq.eta_low_count * inv_count : 0.0f;
	const bool high_ratio_and_grad = (high_ratio > a.split_ratio_threshold) && ratio_grad_high;
	const float* raw = a.scaling_raw + idx * 3;
	const float max_scale = expApprox(fmaxf(raw[0], fmaxf(raw[1], raw[2])));
	const bool small = max_scale <= a.dense_extent_threshold;
	const bool large = max_scale > a.dense_extent_threshold;
	const bool important = accum_view_count > a.importance_score_threshold;
	const bool clone = small && ((important && (high_ratio_and_grad || clone_grad_high)) || detailScore(stats) > 0.f);
	const bool split = large && ((important && (high_ratio_and_grad || abs_high)) || (valid && detailScore(stats) > 0.f));
	const bool prune = !stats.ever_visible ||
		(low_ratio > a.prune_ratio_threshold && freq.accum_view_count >= a.min_prune_views);
	a.prune_mask[idx] = prune;
	a.final_clone_mask[idx] = clone && !prune;
	a.split_candidates[idx] = split && !prune;
}

struct OptimizerPruneKey
{
	const float* opacity_raw;
	const float2* opacity_moments;
	const bool* prune_mask;
	const bool* clones;
	const bool* splits;
	const DensificationStats* densification_stats;
	int moments_zeroed_step;
	int moment_step;
	float log2_beta2;
	float exclude_opacity_below;
	float denominator_floor;

	__device__ __forceinline__ float operator()(const int idx) const
	{
		const int start_step = max((int)densification_stats[idx].moment_start_step, moments_zeroed_step);
		const float moment = divApprox(opacity_moments[idx].y,
			1.0f - exp2Approx((float)max(moment_step - start_step, 1) * log2_beta2));
		const float opacity = sigmoidApprox(opacity_raw[idx]);
		const float one_minus = 1.0f - opacity;
		const float denominator = fmaxf(one_minus * one_minus, denominator_floor);
		const float score = divApprox(moment, denominator);
		const bool eligible = !prune_mask[idx] && !clones[idx] && !splits[idx]
			&& opacity >= exclude_opacity_below && moment > 0.0f;
		return eligible ? score : CUDART_INF_F;
	}
};

#include "training/densification/prune_select.cuh"

__global__ void __launch_bounds__(kDensityThreads) planSplitGridCUDA(const __grid_constant__ PlanSplitGridArgs a)
{
	const int i = (int)cg::this_grid().thread_rank();
	if (i >= a.n || (long long)i >= *a.count) return;
	const FreqStats freq = a.freq_stats[a.gaussians[i]];
	int k[3];
	bool saturated = false;
	for (int c = 0; c < 3; ++c) {
		k[c] = max((int)freq.split_k[c], 1);
		saturated |= k[c] == kSplitKMax;
		a.split_k[i * 3 + c] = k[c];
	}
	const long long cells = (long long)k[0] * k[1] * k[2];
	a.full[i] = saturated || cells > INT_MAX ? -1ll : cells;
}

template <typename Count>
struct ProbeAxisPartition
{
	Count cells[kProbeAxisCells];

	__device__ explicit ProbeAxisPartition(int children) : cells{children >> 1, children & 1, children >> 1} {}
	__device__ __forceinline__ Count operator[](int cell) const { return cells[cell]; }
};

__device__ __forceinline__ long long keptChildCount(const unsigned int keep_bits, const int kx, const int ky,
	const int kz)
{
	const ProbeAxisPartition<long long> x(kx), y(ky), z(kz);
	long long kept = 0;
	#pragma unroll
	for (int id = 0; id < kProbeCells; ++id)
		if ((keep_bits >> id) & 1u) kept += x[probeCellX(id)] * y[probeCellY(id)] * z[probeCellZ(id)];
	return kept;
}

template <int LANES>
__device__ __forceinline__ unsigned int probeKeepBits(const ProbeCount* __restrict__ cells,
	const float* __restrict__ lossgrad, const int lane, const unsigned int gmask,
	const float probe_split_ratio_threshold, const float probe_loss_ratio_threshold, const float loss_eps)
{
	constexpr int kCells = (kProbeCells + LANES - 1) / LANES;
	float cell_seen[kCells], cell_high[kCells], cell_lossgrad[kCells];
	#pragma unroll
	for (int c = 0; c < kCells; ++c) {
		const int j = lane + c * LANES;
		const ProbeCount cell = (j < kProbeCells) ? cells[j] : ProbeCount{0, 0};
		cell_seen[c] = (float)cell.seen;
		cell_high[c] = (float)cell.high;
		cell_lossgrad[c] = (j < kProbeCells) ? lossgrad[j] : 0.0f;
	}
	float inv_seen[kCells], grad_sum = 0.0f, seen_cells = 0.0f;
	#pragma unroll
	for (int c = 0; c < kCells; ++c) {
		inv_seen[c] = rcpApprox(fmaxf(cell_seen[c], 1.0f));
		if (cell_seen[c] > 0.0f) {
			grad_sum += cell_lossgrad[c] * inv_seen[c];
			seen_cells += 1.0f;
		}
	}
	#pragma unroll
	for (int offset = LANES / 2; offset > 0; offset >>= 1) {
		grad_sum += __shfl_xor_sync(gmask, grad_sum, offset, LANES);
		seen_cells += __shfl_xor_sync(gmask, seen_cells, offset, LANES);
	}
	const float mean_lossgrad = grad_sum * rcpApprox(fmaxf(seen_cells, 1.0f));
	const float inv_mean_lossgrad = rcpApprox(fmaxf(mean_lossgrad, loss_eps));
	unsigned int bits = 0u;
	#pragma unroll
	for (int c = 0; c < kCells; ++c) {
		const int id = lane + c * LANES;
		if (id < kProbeCells) {
			const float raw_score = cell_high[c] * inv_seen[c];
			const bool base_keep = (cell_seen[c] > 0.0f) && (raw_score > probe_split_ratio_threshold);
			const float loss_rel = (mean_lossgrad > loss_eps)
				? cell_lossgrad[c] * inv_seen[c] * inv_mean_lossgrad : 1.0f;
			if (base_keep && (loss_rel >= probe_loss_ratio_threshold)) bits |= 1u << id;
		}
	}
	#pragma unroll
	for (int offset = LANES / 2; offset > 0; offset >>= 1)
		bits |= __shfl_xor_sync(gmask, bits, offset, LANES);
	return bits;
}

template <bool FULL_GRID>
__global__ void __launch_bounds__(kSplitParentThreads) splitParentKeepCountCUDA(
	const __grid_constant__ SplitParentKeepCountArgs a)
{
	constexpr int kLanes = FULL_GRID ? 1 : kSplitParentLanes;
	constexpr int kParents = kSplitParentThreads / kLanes;
	const long long parents = min(*a.count, (long long)a.n);
	const int t = (int)blockIdx.x * kSplitParentThreads + (int)threadIdx.x;
	if (t < a.n && (long long)t >= parents) a.repeats[t] = 0;
	const int g = (int)threadIdx.x / kLanes;
	const int lane = (int)threadIdx.x % kLanes;
	const int groups = (int)gridDim.x * kParents;
	for (int p = (int)blockIdx.x * kParents + g; (long long)p < parents; p += groups) {
		if constexpr (FULL_GRID) {
			const long long cells = a.full[p];
			if (cells < 0) atomicOr(a.flag, 1ull);
			a.repeats[p] = cells < 0 ? 0 : cells;
		} else {
			const unsigned int gmask = ((1u << kLanes) - 1u) << (((int)threadIdx.x & 31) & ~(kLanes - 1));
			const int probe_slot = a.probe_slot[a.gaussians[p]];
			const unsigned int bits = probeKeepBits<kLanes>(a.probe_count + (size_t)probe_slot * kProbeCells,
				a.probe_lossgrad + (size_t)probe_slot * kProbeCells, lane, gmask, a.probe_split_ratio_threshold,
				a.probe_loss_ratio_threshold, a.loss_eps);
			if (lane == 0) {
				a.keep_bits[p] = bits;
				if (a.full[p] < 0) {
					atomicOr(a.flag, 1ull);
					a.repeats[p] = 0;
				} else {
					const int kx = a.split_k[p * 3 + 0], ky = a.split_k[p * 3 + 1], kz = a.split_k[p * 3 + 2];
					a.repeats[p] = keptChildCount(bits, kx, ky, kz);
				}
			}
		}
	}
}

__global__ void __launch_bounds__(kSplitPlanTotalsThreads) splitPlanTotalsCUDA(
	const __grid_constant__ SplitPlanTotalsArgs a)
{
	const long long count = a.event_counts_and_flags[kEvSplit];
	const long long total = count > 0 ? a.starts[count - 1] + a.repeats[count - 1] : 0;
	a.event_counts_and_flags[kEvTotal] = total;
	const long long fresh = a.event_counts_and_flags[kEvClone] + total;
	const bool fit = a.n + fresh <= a.capacity && (!a.probes || a.probe_used + fresh <= a.capacity);
	a.event_counts_and_flags[kEvFits] = (a.event_counts_and_flags[kEvFlag] == 0 && fit) ? 1 : 0;
}

__global__ void __launch_bounds__(kDensityThreads) densifyAndCloneCUDA(const __grid_constant__ DensifyAndCloneArgs a)
{
	if (a.event_counts_and_flags[kEvFits] == 0) return;
	const long long k = a.event_counts_and_flags[kEvClone];
	for (long long j = linearThreadIndex64(); j < k; j += (long long)gridDim.x * blockDim.x)
	{
		const long long src = a.gaussians[j], dst = a.n + j;
		for (int f = 0; f < a.plan.count; ++f)
		{
			const CloneAppendField fd = a.plan.fields[f];
			memcpy(fd.base + dst * fd.element_bytes, fd.base + src * fd.element_bytes, (size_t)fd.element_bytes);
		}
		if (a.slot != nullptr) a.slot[dst] = (int)(a.probe_used + j);
	}
}

__device__ __forceinline__ int lastStartLE(const long long* __restrict__ starts, const int K, const long long j)
{
	int lo = 0, hi = K - 1;
	while (lo < hi) {
		const int mid = (lo + hi + 1) >> 1;
		if (starts[mid] <= j) lo = mid; else hi = mid - 1;
	}
	return lo;
}

__device__ __forceinline__ int keptCellFlat(const unsigned int keep_bits, const int kx, const int ky,
	const int kz, int r)
{
	const ProbeAxisPartition<int> x(kx), y(ky), z(kz);
	int line[kProbePlaneCells], slab[kProbeAxisCells];
	#pragma unroll
	for (int cx = 0; cx < kProbeAxisCells; ++cx) {
		slab[cx] = 0;
		#pragma unroll
		for (int cy = 0; cy < kProbeAxisCells; ++cy) {
			int kept = 0;
			#pragma unroll
			for (int cz = 0; cz < kProbeAxisCells; ++cz)
				if ((keep_bits >> (kProbePlaneCells * cx + kProbeAxisCells * cy + cz)) & 1u) kept += z[cz];
			line[kProbeAxisCells * cx + cy] = kept;
			slab[cx] += kept * y[cy];
		}
	}
	int cx = 0;
	int ix = 0;
	while (r >= x[cx] * slab[cx]) { r -= x[cx] * slab[cx]; ix += x[cx]; ++cx; }
	ix += r / slab[cx];
	r %= slab[cx];
	int cy = 0;
	int iy = 0;
	while (r >= y[cy] * line[kProbeAxisCells * cx + cy])
	{
		r -= y[cy] * line[kProbeAxisCells * cx + cy];
		iy += y[cy];
		++cy;
	}
	iy += r / line[kProbeAxisCells * cx + cy];
	r %= line[kProbeAxisCells * cx + cy];
	int cz = 0;
	int iz = 0;
	for (;;) {
		const int width = ((keep_bits >> (kProbePlaneCells * cx + kProbeAxisCells * cy + cz)) & 1u) ? z[cz] : 0;
		if (r < width)
			break;
		r -= width;
		iz += z[cz];
		++cz;
	}
	iz += r;
	return (ix * ky + iy) * kz + iz;
}

__device__ __forceinline__ float3 offsetSplitCentre(const float3 parent, const float* R,
	const float lx, const float ly, const float lz)
{
	return {
		parent.x + (R[0] * lx + R[1] * ly + R[2] * lz), parent.y + (R[3] * lx + R[4] * ly + R[5] * lz),
		parent.z + (R[6] * lx + R[7] * ly + R[8] * lz)};
}

template <bool FULL_GRID>
__device__ __forceinline__ void writeAnalyticSplitChild(
	const int j, const int K, const int n_old, const int slot_base, const DensifyAndSplitArgs& a)
{
	const long long* const starts = a.starts;
	const int* const split_k = a.split_k;
	float* const __restrict__ xyz_storage = a.xyz_storage;
	float* const __restrict__ scaling_storage = a.scaling_storage;
	const int p = lastStartLE(starts, K, (long long)j);
	const int pidx = (int)a.split_indices[p];
	const int kx = split_k[p * 3 + 0], ky = split_k[p * 3 + 1], kz = split_k[p * 3 + 2];
	const int r = (int)((long long)j - starts[p]);
	const int flat = FULL_GRID ? r : keptCellFlat(a.keep_bits[p], kx, ky, kz, r);
	if (r == 0) a.parents_with_children[pidx] = true;
	a.child_parents[j] = pidx;
	const int dst = n_old + j;
	const int iz = flat % kz;
	const int iy = (flat / kz) % ky;
	const int ix = flat / (ky * kz);
	const float gx = (float)ix - (float)(kx - 1) * 0.5f;
	const float gy = (float)iy - (float)(ky - 1) * 0.5f;
	const float gz = (float)iz - (float)(kz - 1) * 0.5f;
	const float raw0 = scaling_storage[pidx * 3 + 0], raw1 = scaling_storage[pidx * 3 + 1],
		raw2 = scaling_storage[pidx * 3 + 2];
	const float new_scaling_x = raw0 - a.structure_child_scale_power * logApprox((float)kx);
	scaling_storage[dst * 3 + 0] = new_scaling_x;
	const float new_scaling_y = raw1 - a.structure_child_scale_power * logApprox((float)ky);
	scaling_storage[dst * 3 + 1] = new_scaling_y;
	const float new_scaling_z = raw2 - a.structure_child_scale_power * logApprox((float)kz);
	scaling_storage[dst * 3 + 2] = new_scaling_z;
	constexpr float kSqrt12 = 3.4641016151377544f;
	const float local_x = kSqrt12 * gx * divApprox(expApprox(raw0), (float)kx);
	const float local_y = kSqrt12 * gy * divApprox(expApprox(raw1), (float)ky);
	const float local_z = kSqrt12 * gz * divApprox(expApprox(raw2), (float)kz);
	const vec4 q = loadRotation(a.rotation_storage, pidx);
	float R[9];
	quatToRotationRowMajor(q, R);
	const float3 parent = {xyz_storage[pidx * 3 + 0], xyz_storage[pidx * 3 + 1], xyz_storage[pidx * 3 + 2]};
	const float3 new_xyz = offsetSplitCentre(parent, R, local_x, local_y, local_z);
	xyz_storage[dst * 3 + 0] = new_xyz.x;
	xyz_storage[dst * 3 + 1] = new_xyz.y;
	xyz_storage[dst * 3 + 2] = new_xyz.z;
	if (a.probe_slot != nullptr) a.probe_slot[dst] = slot_base + j;
	storeRotation(a.rotation_storage, dst, q);
	a.dc_storage[dst] = a.dc_storage[pidx];
	const float new_opacity = childOpacityLogit(a.opacity_storage[pidx], a.structure_child_opacity_scale);
	a.opacity_storage[dst] = new_opacity;
}

template <bool FULL_GRID>
__global__ void __launch_bounds__(kDensityThreads) densifyAndSplitCUDA(const __grid_constant__ DensifyAndSplitArgs a)
{
	if (a.event_counts_and_flags[kEvFits] == 0) return;
	const long long total = a.event_counts_and_flags[kEvTotal];
	const int K = (int)a.event_counts_and_flags[kEvSplit];
	const int n_old = a.n + (int)a.event_counts_and_flags[kEvClone];
	const int slot_base = (int)(a.probe_used + a.event_counts_and_flags[kEvClone]);
	for (long long j = linearThreadIndex64(); j < total; j += (long long)gridDim.x * blockDim.x)
		writeAnalyticSplitChild<FULL_GRID>((int)j, K, n_old, slot_base, a);
}

__device__ __forceinline__ void longAxisSplitElements(
	const unsigned int K, const unsigned int first, const unsigned int stride, const int n,
	const long long* __restrict__ split_indices, const DensifyProbeArgs& probes, const Divisor probe_windows,
	int* __restrict__ slot, const long long probe_used, const long long capacity)
{
	const unsigned int total = K * (1u + probe_windows.d);
	const bool recycle = probes.retired && *probes.retired_count == K;
	const bool fresh = probe_used + K <= capacity;
	for (unsigned int u = first; u < total; u += stride)
	{
		if (u < K)
		{
			if (recycle)
				slot[n + u] = slot[probes.retired[u]];
			else if (slot != nullptr && fresh)
				slot[n + u] = (int)(probe_used + u);
			continue;
		}
		unsigned int w;
		const unsigned int j = divide(u - K, probe_windows, w);
		unsigned int* tensor = probes.tensors[0];
		int probe_words = probes.probe_words[0];
		#pragma unroll
		for (int g = 1; g < kDensifyProbeTensorsMax; ++g)
		{
			const unsigned int windows = (unsigned int)STORAGE::probeWindows(probe_words);
			if (w >= windows)
			{
				w -= windows;
				tensor = probes.tensors[g];
				probe_words = probes.probe_words[g];
			}
		}
		const uintptr_t begin = reinterpret_cast<uintptr_t>(tensor + (long long)slot[split_indices[j]] * probe_words);
		STORAGE::zeroWindow16(begin, begin + (uintptr_t)probe_words * 4u, w);
		if (recycle) {
			// Read the old slot directly. Another block may still be writing the child index.
			const auto dst = reinterpret_cast<uintptr_t>(tensor + (long long)slot[probes.retired[j]] * probe_words);
			STORAGE::zeroWindow16(dst, dst + (uintptr_t)probe_words * 4u, w);
		}
	}
}

__global__ void __launch_bounds__(kLongAxisSplitThreads) longAxisSplitCUDA(const __grid_constant__ LongAxisSplitArgs a)
{
	const long long parents = *a.parents_count;
	if ((long long)a.n_old + parents > a.capacity) return;
	if (blockIdx.x >= a.split_blocks)
	{
		longAxisSplitElements((unsigned int)parents, (blockIdx.x - a.split_blocks) * blockDim.x + threadIdx.x,
			(gridDim.x - a.split_blocks) * blockDim.x, a.n_old, a.split_indices, a.probes, a.probe_windows,
			a.slot, a.probe_used, a.capacity);
		return;
	}
	const int p = (int)cg::this_grid().thread_rank();
	if (p >= parents) return;
	const int pidx = (int)a.split_indices[p];
	const int child_gaussian = a.n_old + p;

	const vec3 parent_xyz(a.xyz[pidx * 3 + 0], a.xyz[pidx * 3 + 1], a.xyz[pidx * 3 + 2]);
	float parent_scaling[3];
	#pragma unroll
	for (int k = 0; k < 3; ++k) {
		parent_scaling[k] = a.scaling_raw[pidx * 3 + k];
	}
	const vec4 parent_rotation = loadRotation(a.rotation_raw, pidx);
	const float parent_opacity = a.opacity_raw[pidx];

	// Standard gives the later axis precedence when scales tie.
	int axis = parent_scaling[0] > parent_scaling[1] ? 0 : 1;
	if (parent_scaling[2] >= parent_scaling[axis]) axis = 2;
	const float max_raw = parent_scaling[axis];
	const float max_s = expApprox(max_raw);

	const float new_scaling_x = parent_scaling[0] + (axis == 0 ? a.log_long_axis_scale : a.log_other_axis_scale);
	const float new_scaling_y = parent_scaling[1] + (axis == 1 ? a.log_long_axis_scale : a.log_other_axis_scale);
	const float new_scaling_z = parent_scaling[2] + (axis == 2 ? a.log_long_axis_scale : a.log_other_axis_scale);
	const float new_opacity = childOpacityLogit(parent_opacity, a.densify_child_opacity_scale);

	float R[9];
	quatToRotationRowMajor(parent_rotation, R);
	const vec3 direction = axis == 0 ? vec3(R[0], R[3], R[6])
		: axis == 1 ? vec3(R[1], R[4], R[7]) : vec3(R[2], R[5], R[8]);
	const float local_offset = max_s * a.densify_child_offset;
	const vec3 displacement(__fmul_rn(direction.x, local_offset), __fmul_rn(direction.y, local_offset),
		__fmul_rn(direction.z, local_offset));

	#pragma unroll
	for (int c = 0; c < 2; ++c) {
		const int dst = (c == 0) ? pidx : child_gaussian;
		const vec3 new_xyz = c == 0 ? parent_xyz + displacement : parent_xyz - displacement;
		a.xyz[dst * 3 + 0] = new_xyz.x;
		a.xyz[dst * 3 + 1] = new_xyz.y;
		a.xyz[dst * 3 + 2] = new_xyz.z;

		a.scaling_raw[dst * 3 + 0] = new_scaling_x;
		a.scaling_raw[dst * 3 + 1] = new_scaling_y;
		a.scaling_raw[dst * 3 + 2] = new_scaling_z;
		a.opacity_raw[dst] = new_opacity;
	}
	storeRotation(a.rotation_raw, child_gaussian, parent_rotation);
	a.dc[child_gaussian] = a.dc[pidx];
}

__device__ __forceinline__ bool shouldPruneByOpacityOrScale(
	const int i, const float* __restrict__ opacity, const float* __restrict__ scaling,
	const float min_opacity, const int max_scale_gate, const float max_scale_threshold)
{
	const float activated_opacity = sigmoidApprox(opacity[i]);
	bool prune_mask = activated_opacity < min_opacity;
	if (max_scale_gate)
	{
		const float max_scale = expApprox(maxPropagateNaN(maxPropagateNaN(scaling[i * 3 + 0], scaling[i * 3 + 1]),
			scaling[i * 3 + 2]));
		const bool big_points_ws = max_scale > max_scale_threshold;
		prune_mask = prune_mask || big_points_ws;
	}
	return prune_mask;
}

__device__ inline long long gaussianCount(const AllGaussians& gaussians)
{
	return gaussians.n;
}

__device__ inline long long gaussianCount(const DensifyGaussians& gaussians)
{
	const long long K = *gaussians.count;
	return (long long)gaussians.n + (((long long)gaussians.n + K <= gaussians.capacity) ? K : 0);
}

__device__ inline long long gaussianCount(const StructureEventGaussians& gaussians)
{
	const long long* const counts = gaussians.event_counts_and_flags;
	return counts[kEvFits] == 0 ? 0 : (long long)gaussians.n + counts[kEvClone] + counts[kEvTotal];
}

template <typename Live, bool SURVIVORS>
__global__ void __launch_bounds__(kDensityThreads) pruneMaskCUDA(const __grid_constant__ PruneMaskArgs<Live> a)
{
	const int i = (int)cg::this_grid().thread_rank();
	if (i >= a.gaussian_count) return;
	bool prune_mask = (long long)i >= gaussianCount(a.live) || !isfinite(a.opacity[i])
		|| shouldPruneByOpacityOrScale(i, a.opacity, a.scaling, a.min_opacity, a.max_scale_gate, a.max_scale);
	if (a.custom_prune != nullptr && i < a.n_custom) prune_mask = prune_mask || a.custom_prune[i];
	if (a.parents_with_children != nullptr) prune_mask = prune_mask || a.parents_with_children[i];
	a.out[i] = SURVIVORS ? !prune_mask : prune_mask;
}

constexpr long long kMortonAxisMax = (1ll << kMortonAxisBits) - 1;

__device__ __forceinline__ unsigned long long prepMorton(unsigned long long v)
{
	v = (v | (v << 32)) & 0x001F00000000FFFFULL;
	v = (v | (v << 16)) & 0x001F0000FF0000FFULL;
	v = (v | (v << 8)) & 0x100F00F00F00F00FULL;
	v = (v | (v << 4)) & 0x10C30C30C30C30C3ULL;
	v = (v | (v << 2)) & 0x1249249249249249ULL;
	return v;
}

constexpr float kMortonMinAxisSpan = 1e-12f;

__device__ __forceinline__ int64_t coord2Morton(const float* p, const float* mn, const float* mx)
{
	unsigned long long code = 0;
	#pragma unroll
	for (int c = 0; c < 3; ++c) {
		float denom = mx[c] - mn[c];
		denom = denom < kMortonMinAxisSpan ? kMortonMinAxisSpan : denom;
		const float q = (p[c] - mn[c]) * ((float)kMortonAxisMax * rcpApprox(denom));
		long long v = __float2ll_rz(q);
		v = v < 0 ? 0 : (v > kMortonAxisMax ? kMortonAxisMax : v);
		code |= prepMorton(static_cast<unsigned long long>(v)) << c;
	}
	return static_cast<int64_t>(code);
}

__device__ __forceinline__ int64_t mortonGaussianCount(const MortonGaussianCount r)
{
	if (r.gate != nullptr) {
		const long long g = *r.gate;
		if (g < r.lo || g > r.hi) return 0;
	}
	return static_cast<int64_t>(*r.count);
}

__device__ __forceinline__ void reduceBounds(float (&s)[6][kBoundsThreads])
{
	__syncthreads();
	for (int w = kBoundsThreads/2; w > 0; w >>= 1) {
		if (threadIdx.x < w) {
			#pragma unroll
			for (int c = 0; c < 3; ++c) {
				s[c][threadIdx.x] = minPropagateNaN(s[c][threadIdx.x], s[c][threadIdx.x+w]);
				s[3+c][threadIdx.x] = maxPropagateNaN(s[3+c][threadIdx.x], s[3+c][threadIdx.x+w]);
			}
		}
		__syncthreads();
	}
}

__global__ void __launch_bounds__(kBoundsThreads) reduceMortonBoundsPartialCUDA(
	const float* __restrict__ xyz, const int64_t* __restrict__ gaussians, const MortonGaussianCount live,
	float* __restrict__ partial)
{
	__shared__ float s[6][kBoundsThreads];
	const int64_t m = mortonGaussianCount(live);
	const int64_t need = (m + kBoundsThreads - 1) / kBoundsThreads;
	const int64_t blocks = need < kBoundsMaxBlocks ? need : kBoundsMaxBlocks;
	if (int64_t(blockIdx.x) >= blocks) {
		if (threadIdx.x < 6)
			partial[blockIdx.x*6 + threadIdx.x] = threadIdx.x < 3 ? CUDART_INF_F : -CUDART_INF_F;
		return;
	}
	float v[6];
	bool any = false;
	for (int64_t i = linearThreadIndex64(); i < m; i += blocks * blockDim.x) {
		const float* p = xyz + 3*gaussians[i];
		#pragma unroll
		for (int c = 0; c < 3; ++c) {
			const float x = p[c];
			v[c] = any ? minPropagateNaN(v[c], x) : x;
			v[3+c] = any ? maxPropagateNaN(v[3+c], x) : x;
		}
		any = true;
	}
	#pragma unroll
	for (int c = 0; c < 3; ++c) {
		s[c][threadIdx.x] = any ? v[c] : CUDART_INF_F;
		s[3+c][threadIdx.x] = any ? v[3+c] : -CUDART_INF_F;
	}
	reduceBounds(s);
	if (threadIdx.x < 6) partial[blockIdx.x*6 + threadIdx.x] = s[threadIdx.x][0];
}

__global__ void __launch_bounds__(kBoundsThreads) reduceMortonBoundsFinalCUDA(
	const float* __restrict__ partial, const int blocks, float* __restrict__ bounds, const MortonGaussianCount live,
	const unsigned int cap, unsigned int* __restrict__ sort_count)
{
	__shared__ float s[6][kBoundsThreads];
	#pragma unroll
	for (int c = 0; c < 3; ++c) {
		s[c][threadIdx.x] = CUDART_INF_F;
		s[3+c][threadIdx.x] = -CUDART_INF_F;
	}
	for (int b = threadIdx.x; b < blocks; b += blockDim.x) {
		#pragma unroll
		for (int c = 0; c < 3; ++c) {
			s[c][threadIdx.x] = minPropagateNaN(s[c][threadIdx.x], partial[b*6 + c]);
			s[3+c][threadIdx.x] = maxPropagateNaN(s[3+c][threadIdx.x], partial[b*6 + 3 + c]);
		}
	}
	reduceBounds(s);
	if (threadIdx.x < 6) bounds[threadIdx.x] = s[threadIdx.x][0];
	if (threadIdx.x == 0) {
		const int64_t m = mortonGaussianCount(live);
		*sort_count = m < 0 ? 0u : (m > (int64_t)cap ? cap : (unsigned int)m);
	}
}

__global__ void __launch_bounds__(kDensityThreads) encodeMortonKeysCUDA(const float* __restrict__ xyz,
	const int64_t* __restrict__ gaussians, const float* __restrict__ bounds, uint64_t* __restrict__ low_keys,
	uint32_t* __restrict__ high, const MortonGaussianCount live)
{
	const int64_t i = linearThreadIndex64();
	if (i >= mortonGaussianCount(live)) return;
	const uint64_t code = static_cast<uint64_t>(coord2Morton(xyz + 3*gaussians[i], bounds, bounds + 3));
	low_keys[i] = (code << 32) | static_cast<uint64_t>(i);
	high[i] = static_cast<uint32_t>(code >> 32);
}

__global__ void __launch_bounds__(kDensityThreads) packMortonHighKeysCUDA(const uint64_t* __restrict__ sorted_low,
	const uint32_t* __restrict__ high, uint64_t* __restrict__ high_keys, const unsigned int* __restrict__ count)
{
	const unsigned int j = (unsigned int)cg::this_grid().thread_rank();
	if (j >= *count) return;
	const uint32_t i = static_cast<uint32_t>(sorted_low[j]);
	high_keys[j] = (static_cast<uint64_t>(high[i]) << 32) | i;
}

__global__ void __launch_bounds__(kDensityThreads) gatherMortonOrderedGaussiansCUDA(const uint64_t* __restrict__ sorted,
	const int64_t* __restrict__ gaussians, int64_t* __restrict__ out, const unsigned int* __restrict__ count)
{
	const unsigned int j = (unsigned int)cg::this_grid().thread_rank();
	if (j >= *count) return;
	out[j] = gaussians[static_cast<uint32_t>(sorted[j])];
}

namespace DENSIFICATION
{
namespace
{
unsigned int gridStrideBlocks(const long long upper)
{
	const long long b = blocksFor(upper, 256);
	return (unsigned int)std::max<long long>(1, std::min<long long>(b, 1024));
}
}

void selectLongAxisParents(const SelectLongAxisParentsArgs& a, const cudaStream_t stream)
{
	const auto kernel = a.opacity != nullptr ? selectLongAxisParentsCUDA<true> : selectLongAxisParentsCUDA<false>;
	launch_graph::launchKernel(stream, kernel, blocksFor(a.n_points, kDensityThreads), kDensityThreads, 0, a);
}

void structureDensifySelect(const StructureDensifySelectArgs& a, const cudaStream_t stream)
{
	launch_graph::launchKernel(stream, structureDensifySelectCUDA, blocksFor(a.n_points, kDensityThreads), kDensityThreads, 0, a);
}

long long optimizerPruneWorkspaceWords(const int capacity)
{
	return capacity > 0 ? prune_select::workspaceWords(capacity) : 0;
}

namespace {
constexpr int kStructureFamilyLimit = 8;

struct SplitPriority {
	const DensificationStats* stats;
	const FreqStats* frequency;
	const bool* clones;
	const bool* splits;

	__device__ float operator()(int i) const {
		if (!splits[i] && !(clones && clones[i])) return 0.f;
		int cells = 1;
		if (frequency && splits[i]) {
			const auto f = frequency[i];
			for (int axis = 0; axis < 3; ++axis) {
				cells *= max(1, int(f.split_k[axis]));
				if (cells > kStructureFamilyLimit) return 0.f;
			}
		}
		float grad, absolute;
		meanGradients(stats[i], grad, absolute);
		const float priority = fmaxf(fmaxf(grad, absolute), detailScore(stats[i]));
		const float score = fmaxf(priority, .01f*fminf(.15f,stats[i].screen_sigma)) * rsqrtf(float(cells));
		return isfinite(score) ? -score : 0.f;
	}
};

__global__ void keepSplitParents(int n, const float* keys, const bool* selected, bool* clones, bool* splits) {
	const int i = blockIdx.x * blockDim.x + threadIdx.x;
	if (i >= n || (selected[i] && keys[i] < 0.f)) return;
	if (clones) clones[i] = false;
	splits[i] = false;
}
}

void limitSplitParents(int n, int budget, const DensificationStats* stats, const FreqStats* frequency,
	bool* clones, bool* splits, bool* selected, unsigned int* workspace, cudaStream_t stream)
{
	// Reserve whole families before expansion. The probe mask can only reduce their cost.
	const int parents = frequency ? budget / kStructureFamilyLimit : budget;
	if (parents <= 0) {
		if (clones) requireCuda(cudaMemsetAsync(clones,0,n*sizeof(bool),stream),"clear clone mask");
		requireCuda(cudaMemsetAsync(splits,0,n*sizeof(bool),stream),"clear split mask");
		return;
	}
	prune_select::select(n, parents, SplitPriority{stats, frequency, clones, splits}, workspace, selected, stream);
	launch_graph::launchKernel(stream, keepSplitParents, blocksFor(n, kDensityThreads), kDensityThreads, 0,
		n, reinterpret_cast<const float*>(workspace), selected, clones, splits);
}

namespace {
struct RelocationKey {
	const DensificationStats* stats;
	const float* logits;
	const bool* parents;
	RelocationPolicy policy;
	unsigned step;
	float min_alpha, donor_alpha;

	__device__ float operator()(int i) const {
		const auto& s = stats[i];
		const float alpha = sigmoidApprox(logits[i]);
		const bool stale = policy.stale > 0 && step - max(s.last_hit, s.moment_start_step) >= policy.stale;
		const bool weak = s.max_weight > 0.f && s.max_weight < policy.min_weight;
		if (stale || weak || (policy.by_opacity && alpha <= min_alpha))
			return -2.f + fminf(alpha, s.max_weight);
		if (alpha < donor_alpha || (!s.supported_steps && !s.detail_hits)) return 0.f;
		float grad, absolute;
		meanGradients(s, grad, absolute);
		const float footprint = .01f * fminf(.15f,s.screen_sigma);
		const float score = fmaxf(fmaxf(detailScore(s),footprint), fmaxf(grad, absolute));
		return (parents[i] ? 2.f : 0.f) + fminf(1.f, score + .001f*s.max_weight);
	}
};

__global__ void classify(int n, RelocationKey key, unsigned* counts)
{
	const int i = blockIdx.x*blockDim.x + threadIdx.x;
	const float x = i < n ? key(i) : 0.f;
	const unsigned dead = __ballot_sync(0xffffffffu, x < 0.f);
	const unsigned live = __ballot_sync(0xffffffffu, x > 0.f);
	const unsigned split = __ballot_sync(0xffffffffu, x >= 2.f);
	if (!(threadIdx.x & 31)) {
		atomicAdd(counts, __popc(dead));
		atomicAdd(counts+1, __popc(live));
		atomicAdd(counts+2, __popc(split));
	}
}

struct DonorKey {
	RelocationKey key;
	__device__ float operator()(int i) const { return -key(i); }
};
}

int relocate(int n, RelocationPolicy policy, int budget, unsigned step, float min_alpha, float donor_alpha,
	const DensificationStats* stats, const float* logits, bool* dead, bool* parents, bool* selected,
	unsigned int* workspace, cudaStream_t stream)
{
	const RelocationKey key{stats,logits,parents,policy,step,min_alpha,donor_alpha};
	requireCuda(cudaMemsetAsync(workspace,0,3*sizeof(unsigned),stream),"relocation counts");
	classify<<<blocksFor(n,256),256,0,stream>>>(n,key,workspace);
	unsigned counts[3];
	requireCuda(cudaMemcpyAsync(counts,workspace,sizeof(counts),cudaMemcpyDeviceToHost,stream),"relocation counts");
	requireCuda(cudaStreamSynchronize(stream),"relocation readback");
	const int replace = std::min({policy.limit, int(counts[0]), int(counts[1])});
	const int grow = std::min(int(counts[2]), budget < 0 ? n : budget);
	const int donors = std::min(int(counts[1]), grow + replace);
	// Drop one old row for each extra long-axis child in the same Morton gather.
	if (replace) prune_select::select(n,replace,key,workspace,dead,stream);
	if (donors) prune_select::select(n,donors,DonorKey{key},workspace,selected,stream);
	requireCuda(cudaMemcpyAsync(parents,selected,n*sizeof(bool),cudaMemcpyDeviceToDevice,stream),"relocation donors");
	return int(counts[0]);
}

struct OpacityPruneKey
{
	const float* logits;
	__device__ __forceinline__ float operator()(int i) const
	{
		// Positive infinity is reserved for protected entries in the shared selector.
		const float v = logits[i];
		if (isnan(v)) return -CUDART_INF_F;
		return v == CUDART_INF_F ? CUDART_MAX_NORMAL_F : (v == 0.f ? 0.f : v);
	}
};

void markOpacityPrune(int n, int remove, const float* logits, bool* prune_mask, unsigned int* workspace,
	cudaStream_t stream)
{
	prune_select::select(n, remove, OpacityPruneKey{logits}, workspace, prune_mask, stream);
}

void markOptimizerPrune(const int P, const int max_remove, const float* opacity_raw,
	const float2* opacity_moments,
	bool* prune_mask, const bool* clones, const bool* splits, const DensificationStats* densification_stats,
	const int moments_zeroed_step, const int moment_step, const float beta2, const float exclude_opacity_below,
	const float denominator_floor, unsigned int* workspace, const cudaStream_t stream)
{
	const OptimizerPruneKey key{opacity_raw, opacity_moments, prune_mask, clones, splits,
		densification_stats, moments_zeroed_step, moment_step, std::log2(beta2), exclude_opacity_below,
			denominator_floor};
	prune_select::select(P, max_remove, key, workspace, prune_mask, stream);
}

void planSplitGrid(const PlanSplitGridArgs& a, const cudaStream_t stream)
{
	launch_graph::launchKernel(stream, planSplitGridCUDA, blocksFor(a.n, kDensityThreads), kDensityThreads, 0, a);
}

void splitParentKeepCount(const SplitParentKeepCountArgs& a, const cudaStream_t stream)
{
	const auto kernel = a.keep_bits == nullptr ? splitParentKeepCountCUDA<true> : splitParentKeepCountCUDA<false>;
	launch_graph::launchKernel(stream, kernel, blocksFor(a.n, kSplitParentThreads), kSplitParentThreads, 0, a);
}

void splitPlanTotals(const SplitPlanTotalsArgs& a, const cudaStream_t stream)
{
	launch_graph::launchKernel(stream, splitPlanTotalsCUDA, 1, kSplitPlanTotalsThreads, 0, a);
}

void densifyAndClone(const DensifyAndCloneArgs& a, const cudaStream_t stream)
{
	launch_graph::launchKernel(stream, densifyAndCloneCUDA, gridStrideBlocks(a.n), kDensityThreads, 0, a);
}

void densifyAndSplit(const long long children, const DensifyAndSplitArgs& a, const cudaStream_t stream)
{
	const auto kernel = a.keep_bits == nullptr ? densifyAndSplitCUDA<true> : densifyAndSplitCUDA<false>;
	launch_graph::launchKernel(stream, kernel, gridStrideBlocks(children), kDensityThreads, 0, a);
}

void longAxisSplit(const long long* parents_count, const long long capacity, const long long* split_indices,
	const int n_old, const float densify_child_shrink, const float densify_child_opacity_scale,
	const float densify_child_offset, const float other_axis_scale, float* xyz,
	float* scaling_raw, float* rotation_raw, float* dc, float* opacity_raw,
	const DensifyProbeArgs& probes, int* slot,
	const long long probe_used, const cudaStream_t stream)
{
	const unsigned int split_blocks = (unsigned int)blocksFor(n_old, kLongAxisSplitThreads);
	int probe_windows = 0;
	for (int f = 0; f < probes.count; ++f)
		probe_windows += STORAGE::probeWindows(probes.probe_words[f]);
	const long long max_elements = static_cast<long long>(n_old) * (1ll + probe_windows);
	if (max_elements >= (1ll << 32))
		throw std::runtime_error("long_axis_split_and_prune: units must be below 4294967296, got "
			+ std::to_string(max_elements));
	const unsigned int probe_blocks = probes.count > 0
		? static_cast<unsigned int>(std::clamp(blocksFor(max_elements, kLongAxisSplitThreads), 1ll, 2048ll)) : 0u;
	constexpr float kMinimumLogArgument = 1e-6f;
	const float log_long_axis_scale = std::log(std::fmax(1.0f - densify_child_shrink, kMinimumLogArgument));
	const float log_other_axis_scale = other_axis_scale > 0.f ? std::log(other_axis_scale) :
		0.5f * std::log(std::fmax(std::fma(-densify_child_shrink, densify_child_shrink, 1.0f), kMinimumLogArgument));
	launch_graph::launchKernel(stream, longAxisSplitCUDA, split_blocks + probe_blocks, kLongAxisSplitThreads, 0,
		LongAxisSplitArgs{parents_count, capacity, split_indices, n_old,
		log_long_axis_scale, log_other_axis_scale, densify_child_opacity_scale, densify_child_offset, xyz, scaling_raw,
		(vec4*)rotation_raw, (float3*)dc,
		opacity_raw, split_blocks, probes, divisor((uint32_t)probe_windows), slot, probe_used});
}


template <typename Live, bool SURVIVORS>
static void launchPruneMask(const PruneMaskArgs<Live>& args, cudaStream_t stream)
{
	launch_graph::launchKernel(stream, pruneMaskCUDA<Live, SURVIVORS>, blocksFor(args.gaussian_count, kDensityThreads),
		kDensityThreads, 0, args);
}

void pruneMask(const PruneMaskArgs<AllGaussians>& args, cudaStream_t stream)
{
	launchPruneMask<AllGaussians, false>(args, stream);
}

void markSurvivors(const PruneMaskArgs<DensifyGaussians>& args, cudaStream_t stream)
{
	launchPruneMask<DensifyGaussians, true>(args, stream);
}

void markSurvivors(const PruneMaskArgs<StructureEventGaussians>& args, cudaStream_t stream)
{
	launchPruneMask<StructureEventGaussians, true>(args, stream);
}

int mortonBoundsBlocks(const long long upper)
{
	return (int)std::min<long long>(blocksFor(upper, kBoundsThreads), kBoundsMaxBlocks);
}

void mortonOrder(const float* xyz, const int64_t* kept, const MortonGaussianCount& live, const unsigned int cap,
	const int blocks, float* partial, uint64_t* keys, uint32_t* high, unsigned int* count, int64_t* ordered_gaussians,
	void* sort_temp, const cudaStream_t stream)
{
	float* const bounds = partial + blocks * 6;
	uint64_t* const sorted = keys + cap;
	uint64_t* const spare = keys + 2 * (size_t)cap;
	const unsigned int grid = blocksFor(cap, 256);
	launch_graph::launchKernel(stream, reduceMortonBoundsPartialCUDA, blocks, kBoundsThreads, 0, xyz, kept, live,
		partial);
	launch_graph::launchKernel(stream, reduceMortonBoundsFinalCUDA, 1, kBoundsThreads, 0, partial, blocks, bounds, live,
		cap,
		count);
	launch_graph::launchKernel(stream, encodeMortonKeysCUDA, grid, kDensityThreads, 0, xyz, kept, bounds, keys, high,
		live);
	radix_sort::sortKeys(sort_temp, radix_sort::Scratch::Fresh, keys, sorted, spare, cap, count, 32, 64, stream);
	launch_graph::launchKernel(stream, packMortonHighKeysCUDA, grid, kDensityThreads, 0, sorted, high, keys, count);
	radix_sort::sortKeys(sort_temp, radix_sort::Scratch::Reused, keys, sorted, spare, cap, count, 32, 64, stream);
	launch_graph::launchKernel(stream, gatherMortonOrderedGaussiansCUDA, grid, kDensityThreads, 0, sorted, kept, ordered_gaussians,
		count);
}

void loadEventKernels(const DensityEventKinds& events)
{
	constexpr const char* kLoad = "densification kernel load";
	if (events.structure_with_optimizer_prune)
		prune_select::loadKernels<OptimizerPruneKey>();
	if (events.anyStructure())
	{
		loadKernels(kLoad, structureDensifySelectCUDA, planSplitGridCUDA, splitPlanTotalsCUDA, densifyAndCloneCUDA,
			pruneMaskCUDA<StructureEventGaussians, true>);
		if (events.probes)
			loadKernels(kLoad, splitParentKeepCountCUDA<false>, densifyAndSplitCUDA<false>);
		else
			loadKernels(kLoad, splitParentKeepCountCUDA<true>, densifyAndSplitCUDA<true>);
	}
	if (events.long_axis)
		loadKernels(kLoad, selectLongAxisParentsCUDA<false>);
	if (events.long_axis_with_opacity_gate)
		loadKernels(kLoad, selectLongAxisParentsCUDA<true>);
	if (events.anyLongAxis())
		loadKernels(kLoad, longAxisSplitCUDA, pruneMaskCUDA<DensifyGaussians, true>);
	if (events.opacity_prune)
		loadKernels(kLoad, pruneMaskCUDA<AllGaussians, false>);
	if (events.movesGaussians())
	{
		prune_select::loadKernels<SplitPriority>();
		loadKernels(kLoad, keepSplitParents);
		prune_select::loadKernels<OpacityPruneKey>();
		loadKernels(kLoad, reduceMortonBoundsPartialCUDA, reduceMortonBoundsFinalCUDA, encodeMortonKeysCUDA,
			packMortonHighKeysCUDA, gatherMortonOrderedGaussiansCUDA);
		radix_sort::loadSortKeysKernels();
	}
}


}
