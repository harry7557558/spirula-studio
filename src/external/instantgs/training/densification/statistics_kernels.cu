// Modified for Spirula Studio. See README.md for the integration and upstream revision.
#include "training/densification/statistics_kernels.h"
#include "common/cuda.cuh"
#include "common/quantization.cuh"
#include "common/overflow.cuh"
#include "rasterizer/projection.cuh"
#include <cmath>
#include "generated/slang.cuh"
namespace freq_lens {
#include "generated/set_namespace.cuh"
#include "generated/projection_utils.cuh"
}
REGISTER_PAIR_OVERFLOW_TU
namespace
{
constexpr int kGroup = 8;
constexpr int kRotationFloats = 9, kGeometryFloats = kRotationFloats + 3;

__device__ __forceinline__ float2 hashNormal2(const unsigned int seed_hash0, const unsigned int seed_hash1,
	const unsigned int idx)
{
	const unsigned int h1 = pcgHash(idx ^ seed_hash0);
	const unsigned int h2 = pcgHash(idx ^ seed_hash1);
	const float u1 = 1.0f - hashUniform(h1);
	const float u2 = hashUniform(h2);
	const float r = sqrtApprox(-2.0f * logApprox(u1));
	float sin_a, cos_a;
	__sincosf(6.2831853071795864f * u2, &sin_a, &cos_a);
	return make_float2(r * cos_a, r * sin_a);
}

__device__ __forceinline__ void viewRotation(const float* __restrict__ R_view, const float Rl[9], float Rt[9])
{
	#pragma unroll
	for (int i = 0; i < 3; ++i)
		#pragma unroll
		for (int j = 0; j < 3; ++j)
			Rt[i*3 + j] = R_view[i*3 + 0] * Rl[j] + R_view[i*3 + 1] * Rl[3 + j] + R_view[i*3 + 2] * Rl[6 + j];
}

template <int STRIDE>
__device__ __forceinline__ void viewRotationSharedRl(const float* __restrict__ R_view, const volatile float* col,
	float Rt[9])
{
	float Rl[9];
	#pragma unroll
	for (int j = 0; j < 9; ++j)
		Rl[j] = col[j * STRIDE];
	viewRotation(R_view, Rl, Rt);
}

__device__ __forceinline__ void activateScale(const float* __restrict__ sr, float scale[3])
{
	const vec3 activated = activateScale(vec3(sr[0], sr[1], sr[2]));
	scale[0] = activated.x;
	scale[1] = activated.y;
	scale[2] = activated.z;
}

template <typename Tap>
__device__ __forceinline__ void zeroPaddedBilinearTaps(const float x, const float y, const int W, const int H,
	Tap&& tap)
{
	const float fx0 = floorf(x), fy0 = floorf(y);
	const int x0 = (int)fx0, y0 = (int)fy0;
	const float wx1 = x - fx0, wy1 = y - fy0;
	#pragma unroll
	for (int dy = 0; dy <= 1; dy++) {
		const int yy = y0 + dy;
		if (yy < 0 || yy >= H) continue;
		const float wy = dy ? wy1 : 1.f - wy1;
		#pragma unroll
		for (int dx = 0; dx <= 1; dx++) {
			const int xx = x0 + dx;
			if (xx < 0 || xx >= W) continue;
			tap(dy, dx, yy, xx, wy * (dx ? wx1 : 1.f - wx1));
		}
	}
}

__device__ __forceinline__ float sampleFrequency(const __half* __restrict__ st_map, const int st_H, const int st_W,
	const float px, const float py)
{
	float frequency = 0.f;
	zeroPaddedBilinearTaps(px, py, st_W, st_H, [&](int, int, const int yy, const int xx, const float w) {
			frequency += w * __half2float(st_map[(size_t)yy * st_W + xx]);
		});
	constexpr float kSampleOffset = 1e-5f;
	return frequency + kSampleOffset;
}

struct LensJacobian {
	float j00, j02, j11, j12, j01, j10;
};

__device__ inline bool fishJacobian(const FreqCameraArgs& cams, int c, float fx, float fy,
	float3 p, LensJacobian& jac, float2* pixel)
{
	const auto k = make_float4(fx, fy, cams.centres[c].x, cams.centres[c].y);
	FixedArray<float,8> d;
	for (int j = 0; j < 8; ++j) d[j] = cams.coeffs[c][j];
	if (pixel && !freq_lens::fisheye_proj_nav_prism(p, k, d, pixel)) return false;
	const auto a = freq_lens::fisheye_proj_jac_prism(p, k, d);
	jac = {a[0].x, a[0].z, a[1].y, a[1].z, a[0].y, a[1].x};
	return true;
}

__device__ __forceinline__ float projectedAxisLengthSq(const float Rt[9], const float scale[3], const int j,
	const LensJacobian& m)
{
	const float axx = Rt[0*3 + j] * scale[j];
	const float axy = Rt[1*3 + j] * scale[j];
	const float axz = Rt[2*3 + j] * scale[j];
	const float u = m.j00 * axx + m.j02 * axz + m.j01 * axy;
	const float v = m.j11 * axy + m.j12 * axz + m.j10 * axx;
	constexpr float kSquaredLengthOffset = 1e-8f;
	return u * u + v * v + kSquaredLengthOffset;
}

__device__ __forceinline__ bool activeGaussian(const float* __restrict__ c, const float op,
	const float* __restrict__ dL_dmean2D_conic_color, const int idx, const float freq_opacity_threshold,
	const float freq_grad_threshold2)
{
	if (!(c[kCov2DMaxTHit] != 0.0f && op > freq_opacity_threshold))
		return false;
	const float x = dL_dmean2D_conic_color[idx * projected_grads::kRecordFloats];
	const float y = dL_dmean2D_conic_color[idx * projected_grads::kRecordFloats + 1];
	return x * x + y * y > freq_grad_threshold2;
}

__device__ __forceinline__ void projectionJacobian(const float x_z, const float y_z, const float inv_z, const float fx,
	const float fy, const float limx, const float limy, float& J00, float& J02, float& J11, float& J12)
{
	J00 = fx * inv_z;
	J02 = -J00 * fminf(limx, fmaxf(-limx, x_z));
	J11 = fy * inv_z;
	J12 = -J11 * fminf(limy, fmaxf(-limy, y_z));
}

struct FreqCameraTerms
{
	float cx[kFreqMaxViews], cy[kFreqMaxViews];
	float limx[kFreqMaxViews], limy[kFreqMaxViews];
	float fx[kFreqMaxViews], fy[kFreqMaxViews];
	float inv_fx[kFreqMaxViews], inv_fy[kFreqMaxViews];
	float grad_scale[kFreqMaxViews];
};

__device__ __forceinline__ void accumulateFreqCamera(
	const int idx, const float* __restrict__ c, const float2 mean2D, const float Rl[9], const float scale[3],
	const FreqCameraArgs& cams, const FreqCameraTerms& terms, const int cam, FreqStats& stats,
	const float eta_high_threshold, const float eta_low_threshold)
{
	const float cov_xx = c[0], cov_xy = c[1], cov_yy = c[2];
	const float mx = mean2D.x, my = mean2D.y, depth = c[3];

	const float fx = terms.fx[cam], fy = terms.fy[cam];
	const float2 eps = hashNormal2(cams.seed_hash[0][cam], cams.seed_hash[1][cam], (unsigned int)idx);
	constexpr float kMinimumPivot = 1e-6f;
	const float L11 = sqrtApprox(fmaxf(cov_xx, kMinimumPivot));
	const float L21 = divApprox(cov_xy, L11);
	const float L22 = sqrtApprox(fmaxf(cov_yy - L21 * L21, kMinimumPivot));
	const float sx = L11 * eps.x + mx;
	const float sy = my + (L21 * eps.x + L22 * eps.y);

	const float inv_wavelength_min = sampleFrequency(cams.st_map[cam], cams.st_H[cam], cams.st_W[cam], sx, sy);

	LensJacobian m{};
	if (cams.xyz) {
		const auto p = transformPoint4x3(reinterpret_cast<const float3*>(cams.xyz)[idx], cams.view[cam]);
		fishJacobian(cams, cam, fx, fy, p, m, nullptr);
	} else {
		projectionJacobian((mx - terms.cx[cam]) * terms.inv_fx[cam], (my - terms.cy[cam]) * terms.inv_fy[cam],
			rcpApprox(depth), fx, fy, terms.limx[cam], terms.limy[cam], m.j00, m.j02, m.j11, m.j12);
	}
	float Rt[9];
	viewRotation(cams.R_view[cam], Rl, Rt);

	float a2[3];
	#pragma unroll
	for (int j = 0; j < 3; j++)
		a2[j] = projectedAxisLengthSq(Rt, scale, j, m);

	++stats.accum_view_count;
	#pragma unroll
	for (int j = 0; j < 3; j++) {
		const float eta = sqrtApprox(a2[j]) * inv_wavelength_min;
		const int k = __float2int_rz(ceilf(sqrtApprox(fmaxf(eta, 1.0f))));
		stats.split_k[j] = (unsigned short)max((int)stats.split_k[j], min(k, kSplitKMax));
	}

	const float eta_max = sqrtApprox(fmaxf(a2[0], fmaxf(a2[1], a2[2]))) * inv_wavelength_min;
	if (eta_max > eta_high_threshold) {
		++stats.eta_high_count;
	} else if (eta_max <= eta_low_threshold) {
		++stats.eta_low_count;
	}
}

__device__ __forceinline__ float imageGradMagnitude(const __half2* dL_dpixels_px2, const int ig_W, const int ig_H,
	const float px, const float py)
{
	const int px2_rows = pixel2Rows(ig_H);
	const bool one_px2 = ((int)floorf(py) & 1) == 0;
	__half2 px2[2][3];
	float grad_mag = 0.0f;
	zeroPaddedBilinearTaps(px, py, ig_W, ig_H,
		[&](const int dy, const int dx, const int yy, const int xx, const float w) {
			#pragma unroll
			for (int ch = 0; ch < 3; ++ch) {
				if (dy == 0 || !one_px2)
					px2[dx][ch] = dL_dpixels_px2[(ch * px2_rows + (yy >> 1)) * ig_W + xx];
				const __half g = (yy & 1) ? __high2half(px2[dx][ch]) : __low2half(px2[dx][ch]);
				grad_mag += w * fabsf(__half2float(g));
			}
		});
	return grad_mag;
}

template <int PIDS>
__device__ __forceinline__ void updateProbeStats(const int probe_slot, const int lane, const unsigned counts,
	const float (&lossgrad)[PIDS], ProbeCount* __restrict__ probe_count, float* __restrict__ probe_lossgrad_sum)
{
	ProbeCount c[PIDS];
	#pragma unroll
	for (int k = 0; k < PIDS; ++k)
		if (((counts >> (4 * k)) & 0xfu) != 0u)
			c[k] = probe_count[probe_slot * kProbeCells + lane + kGroup * k];
	#pragma unroll
	for (int k = 0; k < PIDS; ++k) {
		const unsigned n_seen = (counts >> (4 * k)) & 0xfu;
		if (n_seen != 0u) {
			c[k].seen += n_seen;
			c[k].high += (counts >> (16 + 4 * k)) & 0xfu;
			probe_count[probe_slot * kProbeCells + lane + kGroup * k] = c[k];
			probe_lossgrad_sum[probe_slot * kProbeCells + lane + kGroup * k] = lossgrad[k];
		}
	}
}

template <int B, int COLS>
__device__ __forceinline__ void accumulateProbeCameras(
	const int idx, const unsigned active_bits, const int lane, const int col, const int n_points,
	const float* __restrict__ cov2D_depth, const Mean2DConicOpacity* __restrict__ means2D_conic_opacity,
	const float (*shared_geometry)[COLS], const FreqCameraArgs& cams, const FreqCameraTerms& terms,
	ProbeCount* __restrict__ probe_count, float* __restrict__ probe_lossgrad_sum, const float probe_radius,
	const int* __restrict__ probe_slots, const float eta_high_threshold)
{
	static_assert(B <= 15, "accumulateProbeCameras: a count field holds at most 15");
	const int probe_slot = probe_slots[idx];
	const float scale[3] = {shared_geometry[kRotationFloats][col], shared_geometry[kRotationFloats + 1][col], shared_geometry[kRotationFloats + 2][col]};

	constexpr int kPids = (kProbeCells + kGroup - 1) / kGroup;
	static_assert(kPids * 4 * 2 <= 32, "accumulateProbeCameras: count fields exceed one word");
	float lossgrad[kPids] = {};
	unsigned counts = 0u;
	#pragma unroll
	for (int c = 0; c < B; ++c) {
		if (!((active_bits >> c) & 1u))
			continue;
		const size_t splat = cams.rows(c*n_points + idx);
		const float2 mean2D = means2D_conic_opacity[splat].xy;
		const float mx = mean2D.x, my = mean2D.y, depth = cov2D_depth[splat * kCov2DDepthFloats + kViewDepth];
		float Rt[9];
		viewRotationSharedRl<COLS>(cams.R_view[c], &shared_geometry[0][col], Rt);
		const __half* st_map = cams.st_map[c];
		const int st_H = cams.st_H[c], st_W = cams.st_W[c];
		const float fx = terms.fx[c], fy = terms.fy[c];
		const __half2* dL_dpixels_px2 = cams.dL_dpixels_px2[c];
		const float cx = terms.cx[c], cy = terms.cy[c];
		const float limx = terms.limx[c], limy = terms.limy[c];
		const float3 origin = cams.xyz
			? transformPoint4x3(reinterpret_cast<const float3*>(cams.xyz)[idx], cams.view[c])
			: make_float3((mx - cx) * (depth * terms.inv_fx[c]), (my - cy) * (depth * terms.inv_fy[c]), depth);
		const float grad_scale = terms.grad_scale[c];

		#pragma unroll
		for (int k = 0; k < kPids; ++k) {
			const int pid = lane + kGroup * k;
			if (pid >= kProbeCells)
				continue;
			const int gx = probeCellX(pid) - 1;
			const int gy = probeCellY(pid) - 1;
			const int gz = probeCellZ(pid) - 1;
			const float lx = (float)gx * probe_radius * scale[0];
			const float ly = (float)gy * probe_radius * scale[1];
			const float lz = (float)gz * probe_radius * scale[2];
			const float pcx = origin.x + (Rt[0] * lx + Rt[1] * ly + Rt[2] * lz);
			const float pcy = origin.y + (Rt[3] * lx + Rt[4] * ly + Rt[5] * lz);
			const float pcz = origin.z + (Rt[6] * lx + Rt[7] * ly + Rt[8] * lz);
			float2 pixel;
			LensJacobian m{};
			if (cams.xyz) {
				if (!fishJacobian(cams, c, fx, fy, {pcx,pcy,pcz}, m, &pixel)) continue;
			} else {
				if (!(pcz > kNearPlane)) continue;
				const float iz = rcpApprox(pcz);
				const float x = pcx * iz, y = pcy * iz;
				pixel = {fx * x + cx, fy * y + cy};
				projectionJacobian(x, y, iz, fx, fy, limx, limy, m.j00, m.j02, m.j11, m.j12);
			}
			const float sxp = pixel.x, syp = pixel.y;
			if (!(sxp >= 0.f && sxp < st_W && syp >= 0.f && syp < st_H)) continue;
			const float inv_pwavelength_min = sampleFrequency(st_map, st_H, st_W, sxp, syp);
			float a_max = 0.0f;
			#pragma unroll
			for (int j = 0; j < 3; ++j)
				a_max = fmaxf(a_max, projectedAxisLengthSq(Rt, scale, j, m));
			const float p_eta_max = sqrtApprox(a_max) * inv_pwavelength_min;

			const int out = probe_slot * kProbeCells + pid;
			if (((counts >> (4 * k)) & 0xfu) == 0u)
				lossgrad[k] = probe_lossgrad_sum[out];
			counts += 1u << (4 * k);
			if (p_eta_max > eta_high_threshold)
				counts += 1u << (16 + 4 * k);
			const float grad_mag = imageGradMagnitude(dL_dpixels_px2, st_W, st_H, sxp, syp);
			lossgrad[k] += grad_mag * grad_scale;
		}
	}
	updateProbeStats(probe_slot, lane, counts, lossgrad, probe_count, probe_lossgrad_sum);
}

constexpr int kThreads = 128;

}

struct FreqStatsArgs
{
	int n_points;
	const unsigned int* visibility_filter_bits;
	const float* cov2D_depth;
	const Mean2DConicOpacity* means2D_conic_opacity;
	const float* opacity_raw;
	const float* scaling_raw;
	const vec4* rotation_raw;
	const float* dL_dmean2D_conic_color;
	FreqCameraArgs cams;
	FreqCameraTerms terms;
	float freq_opacity_threshold;
	float freq_grad_threshold2;
	FreqStats* freq_stats;
	ProbeCount* probe_count;
	float* probe_lossgrad_sum;
	float probe_radius;
	const int* probe_slot;
	float eta_high_threshold;
	float eta_low_threshold;
};

template <int B, bool PROBE>
__global__ void __launch_bounds__(kThreads) updateFreqStatsCUDA(const __grid_constant__ FreqStatsArgs a)
{
	if (pair_overflow::overflowed())
		return;
	static_assert(B >= 1 && B <= kFreqMaxViews, "updateFreqStatsCUDA: 1..kFreqMaxViews cameras");
	__shared__ float shared_geometry[PROBE ? kGeometryFloats : 1][kThreads];
	const int idx = (int)cg::this_grid().thread_rank();
	unsigned active_bits = 0u;
	if (idx < a.n_points) {
		const int words = visibilityWords(a.n_points);
		unsigned int visible_views = 0u;
		#pragma unroll
		for (int c = 0; c < B; ++c)
			visible_views |= (unsigned int)gaussianVisible(a.visibility_filter_bits + c * words, idx) << c;
		if (visible_views != 0u) {
			const float op = sigmoidApprox(a.opacity_raw[idx]);
			float Rl[9], scale[3];
			FreqStats stats;
			bool geometry_loaded = false;
			#pragma unroll
			for (int c = 0; c < B; ++c) {
				if (!viewVisible(visible_views, c))
					continue;
				const size_t splat = a.cams.rows(c*a.n_points + idx);
				const float* cc = a.cov2D_depth + splat * kCov2DDepthFloats;
				if (!activeGaussian(cc, op, a.dL_dmean2D_conic_color, splat,
						a.freq_opacity_threshold, a.freq_grad_threshold2))
					continue;
				if (!geometry_loaded) {
					quatToRotationRowMajor(loadRotation(a.rotation_raw, idx), Rl);
					activateScale(a.scaling_raw + idx * 3, scale);
					stats = a.freq_stats[idx];
					geometry_loaded = true;
				}
				accumulateFreqCamera(idx, cc, a.means2D_conic_opacity[splat].xy, Rl, scale, a.cams,
					a.terms, c, stats, a.eta_high_threshold, a.eta_low_threshold);
				active_bits |= 1u << c;
			}
			if (geometry_loaded) {
				a.freq_stats[idx] = stats;
				if constexpr (PROBE) {
					#pragma unroll
					for (int j = 0; j < kRotationFloats; ++j)
						shared_geometry[j][threadIdx.x] = Rl[j];
					#pragma unroll
					for (int j = 0; j < 3; ++j)
						shared_geometry[kRotationFloats + j][threadIdx.x] = scale[j];
				}
			}
		}
	}
	if constexpr (!PROBE)
		return;
	__syncwarp();
	unsigned rest = __ballot_sync(kFullMask, active_bits != 0u);
	const int warp_lane = (int)threadIdx.x & 31;
	const int group = warp_lane / kGroup;
	const int lane = warp_lane & (kGroup - 1);
	const int warp_first_gaussian = idx - warp_lane;
	while (rest != 0u) {
		unsigned mine = rest;
		#pragma unroll
		for (int g = 0; g < 32 / kGroup - 1; ++g)
			if (g < group)
				mine &= mine - 1u;
		const int src = mine != 0u ? __ffs((int)mine) - 1 : 0;
		const unsigned bits = __shfl_sync(kFullMask, active_bits, src);
		#pragma unroll
		for (int g = 0; g < 32 / kGroup; ++g)
			rest &= rest - 1u;
		if (mine != 0u)
			accumulateProbeCameras<B,
				kThreads>(warp_first_gaussian + src, bits, lane, ((int)threadIdx.x & ~31) + src, a.n_points,
				a.cov2D_depth, a.means2D_conic_opacity, shared_geometry, a.cams, a.terms,
				a.probe_count, a.probe_lossgrad_sum, a.probe_radius, a.probe_slot, a.eta_high_threshold);
	}
}

template <int B>
static decltype(&updateFreqStatsCUDA<B, false>) updateFreqStatsKernel(const bool probes)
{
	return probes ? updateFreqStatsCUDA<B, true> : updateFreqStatsCUDA<B, false>;
}
namespace
{
FreqCameraTerms freqCameraTerms(const FreqCameraArgs& cams, const int B)
{
	FreqCameraTerms t{};
	for (int c = 0; c < B; ++c) {
		const int width = cams.st_W[c], height = cams.st_H[c];
		t.cx[c] = cams.centres[c].x;
		t.cy[c] = cams.centres[c].y;
		const ViewIntrinsics view = viewIntrinsics(width, height, cams.tan_fovx[c], cams.tan_fovy[c]);
		t.limx[c] = view.limx;
		t.limy[c] = view.limy;
		t.fx[c] = view.focal_x;
		t.fy[c] = view.focal_y;
		t.inv_fx[c] = 1.0f / view.focal_x;
		t.inv_fy[c] = 1.0f / view.focal_y;
		t.grad_scale[c] = cams.batch_scale * (height * width) / 3.0f / pixelGradientScale(height * width);
	}
	return t;
}

}

namespace STATISTICS
{
void updateFreqStats(
	int B, 	const int n_points, const unsigned int* visibility_filter_bits, const float* cov2D_depth,
	const Mean2DConicOpacity* means2D_conic_opacity, const float* opacity_raw, const float* scaling_raw,
	const float* rotation_raw, const float* dL_dmean2D_conic_color,
	const FreqCameraArgs& cams, const float freq_opacity_threshold, const float freq_grad_threshold,
	FreqStats* freq_stats, const bool probes, ProbeCount* probe_count, float* probe_lossgrad_sum,
	const float probe_radius, const int* probe_slot, const float eta_high_threshold, const float eta_low_threshold,
	launch_graph::List& record)
{
	decltype(updateFreqStatsKernel<1>(probes)) kernel = nullptr;
	dispatchBatch<1, kFreqMaxViews>(B, [&](auto b) { kernel = updateFreqStatsKernel<decltype(b)::value>(probes); });
	record.add(kernel, blocksFor(n_points, kThreads), kThreads, 0,
		FreqStatsArgs{n_points, visibility_filter_bits, cov2D_depth, means2D_conic_opacity, opacity_raw,
		scaling_raw, (const vec4*)rotation_raw, dL_dmean2D_conic_color, cams,
		freqCameraTerms(cams, B), freq_opacity_threshold, freq_grad_threshold * freq_grad_threshold,
		freq_stats, probe_count, probe_lossgrad_sum,
		probe_radius, probe_slot, eta_high_threshold, eta_low_threshold});
}

void loadFreqStatsKernels(int B, bool probes)
{
	for (int first = 0; first < B; first += kFreqMaxViews)
		dispatchBatch<1, kFreqMaxViews>(freqChunkSize(B - first), [&](auto b) {
			loadKernels("statistics kernel load", updateFreqStatsKernel<decltype(b)::value>(probes));
		});
}


}
