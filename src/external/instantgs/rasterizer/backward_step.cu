// Modified for Spirula Studio. See README.md for the integration and upstream revision.
#include "rasterizer/kernels.h"

#include "common/cuda.cuh"
#include "common/overflow.cuh"
#include "rasterizer/fisheye.cuh"
#include "training/adam.cuh"

#include <algorithm>
#include <cuda_pipeline.h>
#include <math_constants.h>
namespace cg = cooperative_groups;
REGISTER_PAIR_OVERFLOW_TU

namespace SlangProjectionUtils {
#include "generated/set_namespace.cuh"
#include "generated/projection_utils.cuh"
}

namespace SlangPerSplatLosses {
#include "generated/set_namespace.cuh"
#include "generated/per_splat_losses.cuh"
}

__device__ __forceinline__ float length2D(const float x, const float y)
{
	return sqrtApprox(x * x + y * y);
}

namespace
{

__device__ __forceinline__ unsigned long long descendingBlockThreadRank()
{
	return (unsigned long long)(gridDim.x - 1u - blockIdx.x) * blockDim.x + threadIdx.x;
}

__device__ __forceinline__ vec3 colorGradient(
	const Mean2DConicColorGrad* dL_dmean2D_conic_color, const uint32_t* clamped_bits, const int clamp_plane,
		const int idx)
{
	const float4 tail = reinterpret_cast<const float4*>(dL_dmean2D_conic_color)[1];
	vec3 dL_dRGB(tail.y, tail.z, tail.w);
	const uint32_t* const clamp_word = clamped_bits + (idx >> 5);
	const uint32_t bit = 1u << (idx & 31);
	dL_dRGB.x *= (clamp_word[0] & bit) ? 0 : 1;
	dL_dRGB.y *= (clamp_word[clamp_plane] & bit) ? 0 : 1;
	dL_dRGB.z *= (clamp_word[2 * clamp_plane] & bit) ? 0 : 1;
	return dL_dRGB;
}

__device__ void computeColorFromSHPositionGradient(int idx, int deg, const vec3 pos,
	vec3 campos, const signed char* sh_rest, const vec3 dL_dRGB, vec3& direction_out,
	vec3& dL_dmean_accum)
{
	float inv_dir_len;
	const vec3 dir = viewDirection(pos - campos, inv_dir_len);

	ShRestReader sh(sh_rest, idx);

	direction_out = dir;

	vec3 dL_ddir(0.0f);
	const ShDirection d(dir);

	const auto add = [&](int k)
	{
		const vec3 derivative = shRestBasis<true>(k, d);
		const vec3 coefficient = sh[k];
		dL_ddir += derivative * dot(coefficient, dL_dRGB);
	};
	forEachRestCoefficient(deg, add);

	dL_dmean_accum += dnormvdv(dir, dL_ddir, inv_dir_len);
}

__device__ __forceinline__ float inverseDiagonalNumerator(const float opposite_diag, const float mixed,
	const float determinant_residual, const float direct_grad, const float off_diag_grad,
	const float opposite_grad)
{
	const float direct = -opposite_diag * opposite_diag * direct_grad;
	const float coupling = mixed * off_diag_grad;
	return (direct + coupling) + determinant_residual * opposite_grad;
}

// The mean gradient arrives in NDC units and picks up the focal length and inverse depth.

__device__ __forceinline__ float3 computeCov2DBackward(const int idx, const float3 mean, const vec3 scale,
	const mat3& R, const ViewIntrinsics& intrinsics, const float* view_matrix,
	const Mean2DConicColorGrad* dL_dmean2D_conic_color, const float2 grad2d, mat3& grad_scaled_rotation)
{
	const float h_x = intrinsics.focal_x, h_y = intrinsics.focal_y;
	const float limx = intrinsics.limx, limy = intrinsics.limy;
	const float3 dL_dconic = dL_dmean2D_conic_color[idx].dL_dconic2D;
	const float3 mean_view = transformPoint4x3(mean, view_matrix);

	const float inv_tz = rcpApprox(mean_view.z);
	const float2 ratios = perspectiveRatios(mean_view, inv_tz);
	const float3 t = clampCovarianceMean(ratios, mean_view.z, intrinsics);

	const float x_grad_mul = (ratios.x < -limx || ratios.x > limx) ? 0.0f : 1.0f;
	const float y_grad_mul = (ratios.y < -limy || ratios.y > limy) ? 0.0f : 1.0f;

	const ProjectedCov pc = projectCov(t, inv_tz, intrinsics, scale, R, view_matrix);
	const vec3 T0 = pc.T0, T1 = pc.T1;

	const float3 cov = pc.entries();
	const float a = cov.x + kFilterVariance;
	const float b = cov.y;
	const float c = cov.z + kFilterVariance;
	const float denom = a * c - b * b;
	constexpr float kInverseRegularizer = 0.0000001f;
	const float denom2inv = rcpApprox((denom * denom) + kInverseRegularizer);
	float dL_da = 0.0f, dL_db = 0.0f, dL_dc = 0.0f;
	if (denom2inv != 0.0f)
	{
		const float determinant_residual = denom - a * c;
		dL_da = denom2inv * inverseDiagonalNumerator(c, 2 * b * c, determinant_residual,
			dL_dconic.x, dL_dconic.y, dL_dconic.z);
		dL_dc = denom2inv * inverseDiagonalNumerator(a, 2 * a * b, determinant_residual,
			dL_dconic.z, dL_dconic.y, dL_dconic.x);

		const float cross_from_x = b * c * dL_dconic.x;
		const float cross_from_z = a * b * dL_dconic.z;
		const float cross_from_y = (denom + 2 * b * b) * dL_dconic.y;
		dL_db = (denom2inv * 2) * ((cross_from_x - cross_from_y) + cross_from_z);
	}

	const vec3 dL_du0 = (2.0f * dL_da) * pc.u0 + dL_db * pc.u1;
	const vec3 dL_du1 = (2.0f * dL_dc) * pc.u1 + dL_db * pc.u0;
	#pragma unroll
	for (int k = 0; k < 3; ++k)
	{
		grad_scaled_rotation[k] += dL_du0 * T0[k];
		grad_scaled_rotation[k] += dL_du1 * T1[k];
	}

	const vec3 depth_axis = projectAxis(scale, R, vec3(view_matrix[2], view_matrix[6], view_matrix[10]));
	const float dL_dJ02 = dot(depth_axis, dL_du0);
	const float dL_dJ12 = dot(depth_axis, dL_du1);
	const float inv_tz2 = inv_tz * inv_tz;
	const float gx = grad2d.x * intrinsics.inv_tan_fovx;
	const float gy = grad2d.y * intrinsics.inv_tan_fovy;
	const float dL_dtx = x_grad_mul * -h_x * inv_tz2 * dL_dJ02 + gx * inv_tz;
	const float dL_dty = y_grad_mul * -h_y * inv_tz2 * dL_dJ12 + gy * inv_tz;
	// Along a camera ray the projected mean is fixed and unfiltered covariance scales as z^-2.
	const float radial = cov.x * dL_da + cov.y * dL_db + cov.z * dL_dc;
	const float dL_dtz = -2.0f * inv_tz * radial - (ratios.x * dL_dtx + ratios.y * dL_dty);

	return transformVec4x3Transpose({ dL_dtx, dL_dty, dL_dtz }, view_matrix);
}

struct GaussianActivations
{
	vec3 scale;
	vec4 rotation;
	float rotation_inv_norm;
	bool rotation_clamped;
};

__device__ __forceinline__ GaussianActivations activateGaussian(const vec3 scale_raw, const vec4 rotation_raw)
{
	const float norm_squared = rotationNormSquared(rotation_raw);
	const float inv_norm = rotationInverseNorm(norm_squared);
	return {activateScale(scale_raw), rotation_raw * inv_norm, inv_norm, norm_squared < kRotationNormSquaredFloor};
}

__device__ __forceinline__ vec4 quaternionNormalizationBackward(const vec4 rotation, const float inv_norm,
	const vec4 grad_normalized, const bool clamped)
{
	const float g_dot_q = clamped ? 0.0f : dot(grad_normalized, rotation);
	return (grad_normalized - rotation * g_dot_q) * inv_norm;
}

__device__ __forceinline__ void scaleRotationGrad(const GaussianActivations& act, const mat3& R,
	const mat3& grad_scaled_rotation, vec3& grad_scale, vec4& grad_rotation)
{
	const mat3 Rt = transpose(R);
	const mat3 dL_dMt = transpose(grad_scaled_rotation);
	const mat3 dL_dRt(dL_dMt[0] * act.scale.x, dL_dMt[1] * act.scale.y, dL_dMt[2] * act.scale.z);
	grad_scale = vec3(dot(Rt[0], dL_dRt[0]), dot(Rt[1], dL_dRt[1]), dot(Rt[2], dL_dRt[2]));
	grad_rotation = quatToRotationBackward(act.rotation, dL_dRt);
	grad_rotation = quaternionNormalizationBackward(act.rotation, act.rotation_inv_norm, grad_rotation, act.rotation_clamped);
}

__device__ __forceinline__ float2 meanGrad2D(const Mean2DConicColorGrad* __restrict__ dL_dmean2D_conic_color,
	const size_t f)
{
	return dL_dmean2D_conic_color[f].dL_dmean2D;
}
__device__ __forceinline__ float2 absGrad2D(const float2* __restrict__ dL_dmean2D_abs, const size_t f)
{
	return dL_dmean2D_abs != nullptr ? dL_dmean2D_abs[f] : make_float2(0.f, 0.f);
}

__device__ __forceinline__ void addDensificationStats(DensificationStats& stats, const float2 grad,
	const float2 abs_grad, const int views)
{
	// Split thresholds are per image, while Adam consumes the batch loss.
	stats.xyz_gradient_accum += views * length2D(grad.x, grad.y);
	stats.xyz_gradient_accum_abs += views * length2D(abs_grad.x, abs_grad.y);
	++stats.denom;
}

struct CovarianceBackwardResult
{
	float3 mean_gradient;
	unsigned int update_mask;
    unsigned previous;
    float opacity_gradient;
    vec4 orientation{0.f};
    float3 sqrt_scale{};
    float radius = 0.f, extent = 0.f;
    GeometryBias geometry_bias{};
};

template<int B>
__device__ __forceinline__ bool renderGradientIsZero(
	const float* __restrict__ projected_grads, const int P, const int idx, const unsigned int visible_views, ProjectionRows rows)
{
	if (projected_grads[projected_grads::opacityOffset(1, rows.size(B*P)) + idx] != 0.f)
		return false;
	#pragma unroll
	for (int v = 0; v < B; ++v)
	{
		if (!viewVisible(visible_views, v))
			continue;
		const float4* const record = reinterpret_cast<const float4*>(projected_grads)
			+ projected_grads::kRecordVectors * rows(v*P + idx);
		const float4 a = record[0], b = record[1];
		const uint32_t bits = __float_as_uint(a.x) | __float_as_uint(a.y) | __float_as_uint(a.z) | __float_as_uint(a.w)
			| __float_as_uint(b.x) | __float_as_uint(b.y) | __float_as_uint(b.z) | __float_as_uint(b.w);
		if ((bits & 0x7fffffffu) != 0u)
			return false;
	}
	return true;
}

template<int B>
struct BatchIntrinsics
{
	ViewIntrinsics view[B];
};
}

template<int B, int Lens, bool AccumulateOnly>
__device__ __forceinline__ CovarianceBackwardResult computeCov2DAndStep(const int idx, const int P,
	const unsigned int visible_views, const float3* __restrict__ means, const vec3* __restrict__ scales,
	const vec4* __restrict__ rotations, const BatchIntrinsics<B>& intrinsics, const float* __restrict__ viewmatrix,
	const Mean2DConicColorGrad* __restrict__ dL_dmean2D_conic_color, const float2* __restrict__ dL_dmean2D_abs,
	const CameraImageIndicesFor<B>& image_indices, const AdamStep& step, AdamBias& bias, float3& mean, const vec3* campos,
	const float* dL_dopacity)
{
	const int lane = (int)(threadIdx.x & 31);
	const bool valid = idx < P;
	const bool visible_any = visible_views != 0u;
	const bool partial = AccumulateOnly || step.partial;
	CovarianceBackwardResult result{};
    if (valid && (!AccumulateOnly || visible_any) && step.batch.flags && !step.first) result.previous = step.batch.flags[idx];
    const bool prior = result.previous & BatchGradient::Update;
    unsigned flags = result.previous;
	if (__any_sync(kFullMask, !partial && valid && (step.sparse == 0 || visible_any || prior)))
		covAdamPrefetchWarpGaussians(step, idx - lane);
	vec3 scale_raw(0.0f);
	vec4 rotation_raw(0.0f);
	if (visible_any)
	{
		scale_raw = scales[idx];
		rotation_raw = loadRotation(rotations, idx);
		mean = means[idx];
	}
	// Spirula world gradients can reach splats outside every RGB view.
    const bool auxiliary = !AccumulateOnly && valid && (
        (step.ray_xyz && (step.ray_xyz[idx].x || step.ray_xyz[idx].y || step.ray_xyz[idx].z)) ||
        (step.aux_xyz && (step.aux_xyz[3*idx] || step.aux_xyz[3*idx+1] || step.aux_xyz[3*idx+2])) ||
        (step.aux_rot && (step.aux_rot[4*idx] || step.aux_rot[4*idx+1] || step.aux_rot[4*idx+2] || step.aux_rot[4*idx+3])) ||
        (step.aux_scale && (step.aux_scale[3*idx] || step.aux_scale[3*idx+1] || step.aux_scale[3*idx+2])) ||
        (step.geometry_opacity && step.geometry_opacity[idx]) ||
        (step.aux_opacity && step.aux_opacity[idx]));
    const bool skip_main_update = !auxiliary && visible_any && step.sparse != 0
		&& renderGradientIsZero<B>(reinterpret_cast<const float*>(dL_dmean2D_conic_color), P, idx, visible_views, step.rows);
	const bool fisheye = Lens >= 0 ? Lens != 0 : intrinsics.view[0].fisheye;
	vec3 grad_scale(0.f);
	vec4 grad_rotation(0.f);
	mat3 R;
	GaussianActivations activations{};
	if (visible_any && !skip_main_update && !fisheye)
	{
		activations = activateGaussian(scale_raw, rotation_raw);
		R = quatToRotation(activations.rotation);
	}
	const unsigned int cov_views = skip_main_update ? 0u : visible_views;
	static_assert(kRegisterViews == 2, "the register views below");
	const float2 grad2d_views[kRegisterViews] = {
		viewVisible(visible_views, 0) ? meanGrad2D(dL_dmean2D_conic_color, step.rows(idx)) : make_float2(0.f, 0.f),
		viewVisible(visible_views, 1) ? meanGrad2D(dL_dmean2D_conic_color, step.rows(P+idx)) : make_float2(0.f, 0.f)};
	const auto grad2d = [&](const int v)
	{
		return v < kRegisterViews ? grad2d_views[v] : meanGrad2D(dL_dmean2D_conic_color, step.rows(P*v+idx));
	};
    float nearest2 = CUDART_INF_F;
    mat3 grad_scaled_rotation(0.0f);
	float3 mean_grad = {0.0f, 0.0f, 0.0f};
	#pragma unroll
	for (int v = 0; v < B; ++v)
	{
		if (!viewVisible(visible_views, v))
			continue;
        const vec3 delta = vec3(mean.x, mean.y, mean.z) - campos[image_indices.index[v]];
        nearest2 = fminf(nearest2, dot(delta, delta));
        if (skip_main_update) continue;
        const float3 mean_grad_v = fisheye
            ? instant_lens::backward(intrinsics.view[v], viewmatrix + 16u * (unsigned)image_indices.index[v],
                mean, rotation_raw, scale_raw, step.opacity_param[idx], grad2d(v),
                dL_dmean2D_conic_color[step.rows(P*v+idx)].dL_dconic2D, grad_scale, grad_rotation)
            : computeCov2DBackward(0, mean, activations.scale, R, intrinsics.view[v],
			viewmatrix + 16u * (unsigned)image_indices.index[v],
			dL_dmean2D_conic_color + step.rows(P*v+idx), grad2d(v), grad_scaled_rotation);
		mean_grad.x = v == 0 ? mean_grad_v.x : mean_grad.x + mean_grad_v.x;
		mean_grad.y = v == 0 ? mean_grad_v.y : mean_grad.y + mean_grad_v.y;
		mean_grad.z = v == 0 ? mean_grad_v.z : mean_grad.z + mean_grad_v.z;
	}
	if (step.densification_stats != nullptr && visible_any)
	{
		DensificationStats stats = step.densification_stats[idx];
		// Faces of the same input count as one observation. Masked pixels give zero gradient.
		bool supported = false;
		#pragma unroll
		for (int v = 0; v < B; ++v) {
			if (!viewVisible(visible_views, v)) continue;
			const unsigned row = step.rows(P*v+idx);
			const float2 g = absGrad2D(dL_dmean2D_abs, row);
			addDensificationStats(stats, grad2d(v), g, step.total_views);
			if (g.x == 0.f && g.y == 0.f) continue;
			supported = true;
			if (step.projections) {
				// The least negative eigenvalue of the packed conic gives the longest projected sigma.
				const auto c = unpackConicOpacity(step.projections[row]);
				const float eig = .5f*(c.x+c.z+sqrtf((c.x-c.z)*(c.x-c.z)+4.f*c.y*c.y));
				const auto& lens = intrinsics.view[v];
				if (eig < 0.f)
					stats.screen_sigma = fmaxf(stats.screen_sigma, sqrtf(kConicLog2Scale/eig)/min(lens.width,lens.height));
			}
		}
		if (supported) stats.last_hit = step.adam_step;
		if (supported && !(flags & BatchGradient::Supported)) {
            if (stats.supported_steps < 3) ++stats.supported_steps;
            flags |= BatchGradient::Supported;
        }
		stats.ever_visible = 1;
		step.densification_stats[idx] = stats;
	}
	if (visible_any && !skip_main_update)
		result.mean_gradient = mean_grad;

	const bool update = prior || auxiliary || (valid && ((!AccumulateOnly && step.sparse == 0) || visible_any) && !skip_main_update);
	if (cov_views && !fisheye)
		scaleRotationGrad(activations, R, grad_scaled_rotation, grad_scale, grad_rotation);
	if (auxiliary) {
        if (step.aux_scale)
            grad_scale += vec3(step.aux_scale[3*idx], step.aux_scale[3*idx+1], step.aux_scale[3*idx+2]);
        if (step.aux_rot) {
            grad_rotation.x += step.aux_rot[4*idx];
            grad_rotation.y += step.aux_rot[4*idx+1];
            grad_rotation.z += step.aux_rot[4*idx+2];
            grad_rotation.w += step.aux_rot[4*idx+3];
        }
    }
    // A zero-gradient projection can still set the denominator for an auxiliary gradient.
    if (!prior && (flags & BatchGradient::RadiusOnly) && (visible_any || !partial || auxiliary))
        nearest2 = fminf(nearest2, step.batch.scale_nearest[idx].w);
    const bool merge = prior && (!partial || visible_any || auxiliary);
    if (merge) {
        const float4 scale = step.batch.scale_nearest[idx];
        const float4 q = step.batch.rotation[idx];
        grad_scale += vec3(scale.x, scale.y, scale.z);
        grad_rotation.x += q.x;
        grad_rotation.y += q.y;
        grad_rotation.z += q.z;
        grad_rotation.w += q.w;
        nearest2 = fminf(nearest2, scale.w);
    }
    if (partial) {
        if (valid && (!AccumulateOnly || visible_any || step.first)) {
            if (update && (!prior || merge)) {
                step.batch.scale_nearest[idx] = {grad_scale.x, grad_scale.y, grad_scale.z, nearest2};
                step.batch.rotation[idx] = {grad_rotation.x, grad_rotation.y, grad_rotation.z, grad_rotation.w};
                flags = (flags & ~BatchGradient::RadiusOnly) | BatchGradient::Update;
                if (visible_any) flags |= BatchGradient::Color;
            } else if (visible_any && !prior) {
                step.batch.scale_nearest[idx].w = nearest2;
                flags |= BatchGradient::RadiusOnly;
            }
            step.batch.flags[idx] = flags;
        }
        if (!merge) result.previous = 0;
        result.update_mask = __ballot_sync(kFullMask, update && (!prior || merge));
        return result;
    }
    const float alpha = valid ? 1.f / (1.f + expf(-step.opacity_param[idx])) : 0.f;
    const float image_opacity = (visible_any ? dL_dopacity[idx] : 0.f) +
                                (prior ? step.batch.xyz_opacity[idx].w : 0.f);
    result.opacity_gradient = image_opacity * (1.f - alpha) * alpha +
                              (valid && step.geometry_opacity ? step.geometry_opacity[idx] : 0.f);
    const bool rendered = result.opacity_gradient != 0.f;
    if (valid && step.aux_opacity) result.opacity_gradient += step.aux_opacity[idx];
    const bool regularize = valid && (!step.reg_rendered_only || rendered);
    if (regularize) {
        const auto w = step.reg;
        float opacity_reg = 0.f;
        FixedArray<float, 5> weights = {1.f, 1.f, 1.f, 1.f, 1.f};
        float3 s{};
        float4 q{};
        SlangPerSplatLosses::per_splat_losses_bwd(
            reinterpret_cast<const float3*>(scales)[idx], step.opacity_param[idx],
            reinterpret_cast<const float4*>(rotations)[idx], weights, &s, &opacity_reg, &q,
            w.opacity, w.scale, w.ratio, w.shape, w.rank, w.rank3, w.quat, false);
        result.opacity_gradient += opacity_reg;
        grad_scale += vec3(s.x, s.y, s.z);
        grad_rotation.x += q.x;
        grad_rotation.y += q.y;
        grad_rotation.z += q.z;
        grad_rotation.w += q.w;
    }
    if (valid && !visible_any) rotation_raw = loadRotation(rotations, idx);
    result.orientation = activateRotation(rotation_raw);
    // The RGB radius is monotone in distance. nearest2 already spans every camera pass.
    float2 hinge = {};
    float shrink = 0.f;
    const bool relative = step.reg.scale_agnostic && update;
    const bool constrain = regularize && step.screen_limit > 0.f &&
        (step.screen_penalty > 0.f || step.max_log_screen_shrink > 0.f);
    if (relative || constrain) {
        if (!visible_any) scale_raw = scales[idx];
        const float major_log = fmaxf(scale_raw.x, fmaxf(scale_raw.y, scale_raw.z));
        float radius = step.reg.radii ? step.reg.radii[idx] : 0.f;
        if (isfinite(nearest2)) {
            const float dist = sqrtf(nearest2);
            const float r = expf(major_log) * sqrtf(2.f * logf(fmaxf(1.f, 255.f/(1.f+expf(-step.opacity_param[idx])))));
            radius = fmaxf(radius, r / (fmaxf(dist, r) + sqrtf(fmaxf(0.f, dist*dist - r*r))));
        }
        if (constrain && radius > step.screen_limit) {
            const float ratio = radius / step.screen_limit;
            hinge = {step.screen_penalty * log2f(ratio), major_log};
            if (rendered) shrink = fminf(__logf(ratio), step.max_log_screen_shrink);
        }
        if (relative) {
            const float extent = sqrtf(2.f * __logf(fmaxf(1.00001f, 255.f*alpha)));
            result.radius = radius;
            result.extent = extent;
            result.sqrt_scale = {expf(.5f*scale_raw.x), expf(.5f*scale_raw.y), expf(.5f*scale_raw.z)};
        }
    }
	const unsigned int update_mask = __ballot_sync(kFullMask, update);
	const bool sparse_update = update || step.aux_sh;
	const unsigned start = valid && step.moment_history
		? step.moment_history[idx].moment_start_step : 0u;
	if (sparse_update) bias = gaussianBias(step, start);
    const unsigned reset = start < step.adam_step ? max(start, step.moments_zeroed_step) : step.moments_zeroed_step;
    result.geometry_bias = geometryBias(step.adam_step - reset);
    if (valid) {
        scaleAdamStep(step, idx, grad_scale, result.geometry_bias, hinge, shrink);
        rotationAdamStep(step, idx, result.orientation, grad_rotation, result.geometry_bias);
    }
	result.update_mask = update_mask;
	return result;
}

template<int B, bool AccumulateOnly>
__device__ __forceinline__ void computeColorFromSHAndStep(const int idx, const int P, const unsigned int visible_views,
	const float3 mean, const CovarianceBackwardResult& covariance, const AdamBias bias, const int degree,
	const signed char* __restrict__ sh_rest, const uint32_t* __restrict__ clamped_bits,
	const vec3* __restrict__ campos, const Mean2DConicColorGrad* __restrict__ dL_dmean2D_conic_color,
	const float* __restrict__ dL_dopacity, const CameraImageIndicesFor<B>& image_indices,
	const ShAdamState& sh_adam, const AdamStep& step)
{
	const bool partial = AccumulateOnly || step.partial;
	extern __shared__ float sh_batch_view_stage[];
	const bool visible_any = visible_views != 0u;
	const bool update_self = viewVisible(covariance.update_mask, threadIdx.x & 31);
	const unsigned int color_views = update_self ? visible_views : 0u;
	const bool warp_update_color = __any_sync(kFullMask, update_self);
	const vec3 pos(mean.x, mean.y, mean.z);
	vec3 xyz_accum(0.f);
	if (visible_any)
		xyz_accum = vec3(covariance.mean_gradient.x, covariance.mean_gradient.y, covariance.mean_gradient.z);
	if (!AccumulateOnly && update_self && step.aux_xyz)
        xyz_accum += vec3(step.aux_xyz[3*idx], step.aux_xyz[3*idx+1], step.aux_xyz[3*idx+2]);
    if (!AccumulateOnly && update_self && step.ray_xyz) {
        const auto r = step.ray_xyz[idx];
        xyz_accum += vec3(r.x, r.y, r.z);
    }
    constexpr int EARLY = B < 4 ? B : 4;
	vec3 color_gradient[EARLY];
	#pragma unroll
	for (int v = 0; v < EARLY; ++v)
		if (viewVisible(color_views, v))
			color_gradient[v] = colorGradient(dL_dmean2D_conic_color + step.rows(P*v+idx),
				clamped_bits + v * visibilityWords(P), B * visibilityWords(P), idx);
	const bool warp_visible = __any_sync(kFullMask, color_views != 0u);
	if (!partial && degree > 0 && warp_visible)
		shAdamPrefetchWarpGaussians(sh_adam, idx - (int)(threadIdx.x & 31), degree);
	if (warp_update_color && !partial)
	{
		const int lane = (int)(threadIdx.x & 31);
		const int warp_first_gaussian = idx - lane;
		const void* line = nullptr;
		if (lane == 0) line = step.opacity_param + warp_first_gaussian;
		else if (lane == 1) line = step.opacity_moments + warp_first_gaussian;
		if (line != nullptr)
			prefetchL2(line);
	}
	if (degree > 0 && warp_visible)
		shAdamPrefetchWarpValues(sh_adam, idx - (int)(threadIdx.x & 31), degree);
	if (warp_update_color && !partial)
		mainAdamPrefetchWarpGaussians(step, idx - (int)(threadIdx.x & 31));

	vec3 direction[kRegisterViews] = {vec3(0.f), vec3(0.f)};
	vec3 gradient[kRegisterViews] = {vec3(0.f), vec3(0.f)};
	vec3 dc_gradient(0.f);
	#pragma unroll
	for (int v = 0; v < B; ++v)
	{
		if (!viewVisible(color_views, v))
			continue;
		vec3 direction_v(0.f);
		const vec3 gradient_v = v < EARLY ? color_gradient[v]
			: colorGradient(dL_dmean2D_conic_color + step.rows(P*v+idx), clamped_bits + v * visibilityWords(P),
				B * visibilityWords(P), idx);
		dc_gradient = B == 1 ? SH_C0 * gradient_v : dc_gradient + SH_C0 * gradient_v;
		if (degree == 0)
			continue;
		computeColorFromSHPositionGradient(idx, degree, pos, campos[image_indices.index[v]], sh_rest,
				gradient_v, direction_v, xyz_accum);
		if (v < kRegisterViews)
		{
			direction[v] = direction_v;
			gradient[v] = gradient_v;
		}
		else
			shStoreBatchStage(sh_batch_view_stage, v - kRegisterViews, direction_v, gradient_v);
	}

    float accumulated = partial && visible_any ? dL_dopacity[idx] : 0.f;
    if (covariance.previous & BatchGradient::Update) {
        const float4 prev = step.batch.xyz_opacity[idx];
        xyz_accum += vec3(prev.x, prev.y, prev.z);
        dc_gradient += vec3(step.batch.dc[idx], step.batch.dc[P+idx], step.batch.dc[2*P+idx]);
        if (partial) accumulated += prev.w;
    }
    const bool previous_color = covariance.previous & BatchGradient::Color;
    if (partial) {
        if (update_self) {
            step.batch.xyz_opacity[idx] = {xyz_accum.x, xyz_accum.y, xyz_accum.z, accumulated};
            step.batch.dc[idx] = dc_gradient.x;
            step.batch.dc[P+idx] = dc_gradient.y;
            step.batch.dc[2*P+idx] = dc_gradient.z;
        }
        shAdamStepGaussian<B,AccumulateOnly>(sh_adam, idx, degree, direction, gradient, color_views, sh_batch_view_stage,
            0.f, 0.f, step.adam_step, step, previous_color);
        return;
    }
    float3 numerator{xyz_accum.x, xyz_accum.y, xyz_accum.z};
    if (step.reg.scale_agnostic && update_self) {
        const vec4 q = covariance.orientation;
        const float3 v = SlangProjectionUtils::apply_covar_to_vec(
            {q.x, q.y, q.z, q.w}, covariance.sqrt_scale, numerator);
        numerator = {v.x * covariance.extent, v.y * covariance.extent, v.z * covariance.extent};
    }
	const unsigned int update_mask = covariance.update_mask;
	__syncwarp();
	float dc_gradients[3] = {dc_gradient.x, dc_gradient.y, dc_gradient.z};
    if (update_self) {
        constexpr float bound = .5f / .28209479177387814f;
        for (int c=0; c<3; ++c) {
            const int k = 3*idx+c;
            const float value = step.dc_param[k];
            dc_gradients[c] += step.dc_reg * fmaxf(value-bound, 0.f)
                + (step.dc_reg+step.sh_reg) * fminf(value+bound, 0.f)
                + (step.aux_dc ? step.aux_dc[k] : 0.f);
        }
    }
	dcAdamStepGaussian(step, bias, idx, P, dc_gradients, update_self, update_mask);
    if (idx < P) {
        positionAdamStep(step, idx, xyz_accum, numerator, covariance.radius, covariance.geometry_bias);
        opacityAdamStep(step, idx, covariance.opacity_gradient, covariance.geometry_bias);
    }

	shAdamStepGaussian<B,AccumulateOnly>(sh_adam, idx, degree, direction, gradient, color_views, sh_batch_view_stage,
		step.sh_step * bias.step_multiplier, bias.inv_sqrt, step.adam_step, step, previous_color);
}

// Specialize lens and SH paths to limit register pressure on intermediate passes.
template<int B, int Lens = -1, bool AccumulateOnly = false, bool DcOnly = (Lens >= 0)>
__global__ void __launch_bounds__(kShBatchThreads, AccumulateOnly ? 4 : 1) preprocessAndStepCUDA(const int P, const int degree,
	const float3* __restrict__ means, const unsigned int* __restrict__ visibility_filter_bits,
	const vec3* __restrict__ scales, const vec4* __restrict__ rotations, const BatchIntrinsics<B> intrinsics,
	const float* __restrict__ viewmatrix, const signed char* __restrict__ sh_rest,
	const uint32_t* __restrict__ clamped_bits, const vec3* __restrict__ campos,
	const Mean2DConicColorGrad* __restrict__ dL_dmean2D_conic_color, const float2* __restrict__ dL_dmean2D_abs,
	const float* __restrict__ dL_dopacity, const CameraImageIndicesFor<B> image_indices,
	const __grid_constant__ ShAdamState sh_adam, const __grid_constant__ AdamStep step)
{
	if (pair_overflow::overflowed())
		return;
	static_assert(B >= 1 && B <= kMaxBatchViews, "one to kMaxBatchViews views");
	const int idx = (int)descendingBlockThreadRank();
	unsigned int visible_views = 0u;
	if constexpr (B == 1)
		visible_views = idx < P && gaussianVisible(visibility_filter_bits, idx);
	else if (idx < P)
	{
		#pragma unroll
		for (int v = 0; v < B; ++v)
			visible_views |= (unsigned int)gaussianVisible(visibility_filter_bits + v * visibilityWords(P), idx) << v;
	}
	if ((AccumulateOnly || (step.partial && !step.ray_xyz)) && !__any_sync(kFullMask, visible_views != 0u)) {
        if (step.first && idx < P) step.batch.flags[idx] = 0;
        return;
    }
    float3 mean = {0.0f, 0.0f, 0.0f};
	AdamBias bias{};
	const auto covariance = computeCov2DAndStep<B,Lens,AccumulateOnly>(idx, P, visible_views, means, scales,
		rotations, intrinsics, viewmatrix, dL_dmean2D_conic_color, dL_dmean2D_abs, image_indices, step, bias, mean, campos, dL_dopacity);
	computeColorFromSHAndStep<B,AccumulateOnly>(idx, P, visible_views, mean, covariance, bias, DcOnly ? 0 : degree, sh_rest, clamped_bits,
		campos, dL_dmean2D_conic_color, dL_dopacity, image_indices, sh_adam, step);
}

void BACKWARD::preprocessAndStep(int B, int P, int degree, const float3* means,
	const unsigned int* visibility_filter_bits, const vec3* scales, const vec4* rotations, int width, int height,
	const float* tan_fovx, const float* tan_fovy, const float* fisheye, const float* viewmatrix, const signed char* sh_rest,
	const uint32_t* clamped_bits, const vec3* campos, const Mean2DConicColorGrad* dL_dmean2D_conic_color,
	const float2* dL_dmean2D_abs, const float* dL_dopacity, const CameraImageIndices& image_indices,
	const ShAdamState& sh, const AdamStep& step, cudaStream_t stream, launch_graph::List* record)
{
	dispatchBatch<1>(B, [&](auto b) {
		constexpr int batch = decltype(b)::value;
		BatchIntrinsics<batch> intrinsics;
		for (int v = 0; v < batch; ++v)
			intrinsics.view[v] = viewIntrinsics(width, height, tan_fovx[v], tan_fovy[v], fisheye ? fisheye + 8*v : nullptr);
		auto kernel = preprocessAndStepCUDA<batch>;
		// Intermediate sparse views only touch visible splats. The final pass
		// still merges every prior gradient with the world-space losses.
		if constexpr (batch == 1) {
			if (step.partial && step.sparse && !step.ray_xyz && !step.aux_xyz && !step.aux_rot &&
				!step.aux_scale && !step.aux_opacity && !step.geometry_opacity && !step.aux_dc && !step.aux_sh)
				kernel = degree ? (fisheye ? preprocessAndStepCUDA<1,1,true,false> : preprocessAndStepCUDA<1,0,true,false>) :
					(fisheye ? preprocessAndStepCUDA<1,1,true> : preprocessAndStepCUDA<1,0,true>);
		} else if constexpr (batch == 8) {
			if (!degree)
				kernel = fisheye ? preprocessAndStepCUDA<batch,1> : preprocessAndStepCUDA<batch,0>;
		}
		launch_graph::launchOrRecord(stream, record, kernel, dim3(blocksFor(P, kShBatchThreads)),
			dim3(kShBatchThreads), degree ? shBatchStageBytes(batch) : 0,
			P, degree, means, visibility_filter_bits, scales, rotations,
			intrinsics, viewmatrix, sh_rest, clamped_bits, campos, dL_dmean2D_conic_color, dL_dmean2D_abs,
			dL_dopacity, CameraImageIndicesFor<batch>(image_indices), sh, step);
	});
}

void BACKWARD::loadStepKernels(int B)
{
	dispatchBatch<1>(B, [](auto b) { loadKernels("backward kernel load", preprocessAndStepCUDA<decltype(b)::value>); });
}
