// Modified for Spirula Studio. See README.md for the integration and upstream revision.
#pragma once

#include "training/adam.h"
#include "common/gaussian.cuh"
#include "common/quantization.cuh"

__device__ __forceinline__ void storeParamIfChanged(float& param, const float old, const float x)
{
	if (__float_as_uint(x) != __float_as_uint(old))
		param = x;
}

namespace ADAM
{
namespace e4m3
{
__device__ __forceinline__ float meanSquareMomentWeight(const float beta2)
{
	return __fmul_rn(1.0f - beta2, 1.0f / 3.0f);
}

__device__ __forceinline__ unsigned int sharedSecondMomentStep(float* __restrict__ param,
	unsigned int* __restrict__ word_address, const unsigned int word, const unsigned int exponents,
	const float (&gradients)[3], const bool live, const bool update,
	const float beta1, const float beta2, const float moment2_weight, const float eps,
	const float step_size, const float inv_bias_correction2_sqrt,
	const unsigned int step, const int gaussian, const int stream, float (&delta)[3])
{
	float old_value[4];
	dequantizeWord(word, exponents, old_value);
	const float square_sum = __fmaf_rn(gradients[2], gradients[2],
		__fmaf_rn(gradients[1], gradients[1], __fmul_rn(gradients[0], gradients[0])));
	const float root = update
		? sqrtApprox(__fmaf_rn(moment2_weight, square_sum, __fmul_rn(__fmul_rn(old_value[3], old_value[3]), beta2)))
		: old_value[3];
	const float inv_denominator = rcpApprox(__fmaf_rn(root, inv_bias_correction2_sqrt, eps));
	const int root_exponent = blockExponent(warpMaxAbsLive(root, live));
	const float root_scaled = roundStochasticNonNegative(__fmul_rn(root, pow2(-root_exponent)),
		roundingUniform(step, stream, gaussian));

	float scaled_m1[3];
	int m1_exponent[3];
	#pragma unroll
	for (int k = 0; k < 3; ++k)
	{
		const float next_m1 = __fmaf_rn(1.0f - beta1, gradients[k], __fmul_rn(old_value[k], beta1));
		delta[k] = update ? __fmul_rn(__fmul_rn(step_size, next_m1), inv_denominator) : 0.0f;
		if (param != nullptr && live && update)
		{
			const float old_param = param[k];
			storeParamIfChanged(param[k], old_param, __fsub_rn(old_param, delta[k]));
		}
		const float stored = update ? next_m1 : old_value[k];
		m1_exponent[k] = blockExponent(warpMaxAbsLive(stored, live));
		scaled_m1[k] = __fmul_rn(stored, pow2(-m1_exponent[k]));
	}
	const unsigned int next_word = quantizePairRne(scaled_m1[0], scaled_m1[1])
		| (quantizePairRne(scaled_m1[2], root_scaled) << 16);
	if (live && next_word != word)
		*word_address = next_word;
	return packExponents(m1_exponent[0], m1_exponent[1], m1_exponent[2], root_exponent);
}
}

}

__device__ __forceinline__ unsigned int* shStateRow(unsigned int* state, const int row, const long long gaussian)
{
	return recordRow<ADAM::sh_rest::kStateRows>(state, row, gaussian);
}

__device__ __forceinline__ unsigned int* shStateExponentWords(signed char* exponents, const long long gaussian)
{
	return reinterpret_cast<unsigned int*>(recordRow<ADAM::sh_rest::kExponentRows>(exponents, 0, gaussian));
}

__device__ __forceinline__ void shAdamPrefetchWarpGaussians(const ShAdamState& sh, const int warp_first_gaussian,
	const int degree)
{
	const int coefficients = shRestCoefficients(degree);
	const int t = (int)(threadIdx.x & 31);
	if (t < coefficients)
		prefetchL2(shStateRow(sh.state, t + 1, warp_first_gaussian));
	else if (t == coefficients)
		prefetchL2(shStateExponentWords(sh.exponents, warp_first_gaussian));
}

__device__ __forceinline__ void shAdamPrefetchWarpValues(const ShAdamState& sh, const int warp_first_gaussian,
	const int degree)
{
	constexpr int kLineRows = 128 / kExponentBlockGaussians;
	const int row = (int)(threadIdx.x & 31) * kLineRows;
	const int rows = shRestCoefficients(degree) * kShChannels;
	if (row < rows + kLineRows)
		prefetchL2(recordRow<kShRestRows>(sh.param, row < rows ? row : kShRestValues, warp_first_gaussian));
}

__device__ __forceinline__ void mainAdamPrefetchWarpGaussians(const AdamStep& step, const long long warp_first_gaussian)
{
	const int l = (int)(threadIdx.x & 31);
	const void* line = nullptr;
	if (l < 3) line = reinterpret_cast<const char*>(step.dc_param + warp_first_gaussian * 3) + l * 128;
	else if (l == 3) line = step.dc_only ? step.sh_state + warp_first_gaussian : shStateRow(step.sh_state, 0, warp_first_gaussian);
	else if (l < 7) line = reinterpret_cast<const char*>(step.xyz_param + warp_first_gaussian * 3) + (l - 4) * 128;
	else if (l == 9) line = shStateExponentWords(step.sh_exponents, warp_first_gaussian);
	else if (l == 11 || l == 12) line = step.opacity_moments + warp_first_gaussian + (l - 11) * 16;
	else if (l >= 13 && l < 19)
		line = step.position_moments + warp_first_gaussian * 3 + (l - 13) * 16;
	if (line != nullptr)
		prefetchL2(line);
}

__device__ __forceinline__ void covAdamPrefetchWarpGaussians(const AdamStep& step, const long long warp_first_gaussian)
{
	const int l = (int)(threadIdx.x & 31);
	const void* line = nullptr;
	if (l < 6) line = step.scale_moments + warp_first_gaussian * 3 + l * 16;
	else if (l < 14) line = step.rotation_moments + warp_first_gaussian * 4 + (l - 6) * 16;
	if (line != nullptr)
		prefetchL2(line);
}

struct ShCoefficientRecord
{
	unsigned int word;
	unsigned short red_green;
	signed char blue;
};

__device__ __forceinline__ ShCoefficientRecord shLoadCoefficient(const ShAdamState& sh, const int idx,
	const int coefficient)
{
	ShCoefficientRecord record = {0u, 0u, 0};
	if (idx < sh.gaussian_count)
	{
		const int lane = (int)(threadIdx.x & 31);
		const signed char* const sh_rest = shRestRow(sh.param, coefficient, idx);
		record.word = shStateRow(sh.state, coefficient + 1, idx)[lane];
		record.red_green = reinterpret_cast<const unsigned short*>(sh_rest)[lane];
		record.blue = sh_rest[kShBlueOffset + lane];
	}
	return record;
}

template <bool ROUND_INACTIVE, unsigned int STREAM, typename Value>
__device__ __forceinline__ unsigned int quantizeShCoefficient(Value value, bool live, bool owns_exponent,
	unsigned int step, int coefficient, int gaussian, signed char (&sh_rest)[3])
{
	unsigned int word = 0;
	#pragma unroll
	for (int k = 0; k < 3; ++k)
	{
		const float x = value(k);
		const int exponent = ADAM::shRestExponent(warpMaxAbsLive(x, live));
		if (ROUND_INACTIVE || live)
			sh_rest[k] = ADAM::quantizeShRest(x, exponent,
				roundingUniform(step, STREAM + coefficient * static_cast<int>(kAdamRgbStreamStride) + k, gaussian));
		if (owns_exponent)
			word |= (unsigned int)(exponent & 0xff) << (8 * k);
	}
	return word;
}

__device__ __forceinline__ void shAdamStepCoefficient(const ShAdamState& sh, const int idx, const int coefficient,
	const ShCoefficientRecord old, const float (&gradients)[3],
	const float step_size, const float inv_bias_correction2_sqrt, const unsigned int step, const float moment2_weight,
	const bool update, const unsigned int moment_exponent_words, unsigned int& next_moment_exponent_words,
	const unsigned int param_exponent_words, unsigned int& next_param_exponent_words)
{
	const bool live = idx < sh.gaussian_count;
	const int lane = (int)(threadIdx.x & 31);
	float delta[3];
	const unsigned int next_exponents = ADAM::e4m3::sharedSecondMomentStep(nullptr,
		shStateRow(sh.state, coefficient + 1, idx) + lane, old.word,
		__shfl_sync(kFullMask, moment_exponent_words, coefficient), gradients, live, update, sh.beta1, sh.beta2,
		moment2_weight, sh.eps, step_size, inv_bias_correction2_sqrt, step, idx,
		kAdamStreamShRoot + coefficient * kAdamRgbStreamStride, delta);
	const unsigned int param_exponents = __shfl_sync(kFullMask, param_exponent_words, coefficient);
	signed char* const sh_rest = shRestRow(sh.param, coefficient, idx);
	signed char next_values[3];
	const auto next_param_exponents = quantizeShCoefficient<true, kAdamStreamShRest>([&](int k) {
		const signed char old_value = k == 2 ? old.blue : unpackShRedGreen(old.red_green, k);
		return __fsub_rn(__fmul_rn((float)old_value, shRestScale(param_exponents, k)), delta[k]);
	}, live, true, step, coefficient, idx, next_values);
	const unsigned short next_red_green = packShRedGreen(next_values[0], next_values[1]);
	if (live && next_red_green != old.red_green)
		reinterpret_cast<unsigned short*>(sh_rest)[lane] = next_red_green;
	if (live && next_values[2] != old.blue)
		sh_rest[kShBlueOffset + lane] = next_values[2];
	if (lane == coefficient)
	{
		next_moment_exponent_words = next_exponents;
		next_param_exponent_words = next_param_exponents;
	}
}

constexpr int kShBatchThreads = 128;
constexpr int kRegisterViews = 2;

constexpr unsigned int shBatchStageBytes(int views)
{
	return views > kRegisterViews ? (unsigned int)((views - kRegisterViews) * 6 * kShBatchThreads * sizeof(float)) : 0u;
}

__device__ __forceinline__ void shStoreBatchStage(
	float* __restrict__ stage, const int staged, const vec3 direction, const vec3 gradient)
{
	float* const base = stage + staged * 6 * kShBatchThreads + threadIdx.x;
	base[0 * kShBatchThreads] = direction.x;
	base[1 * kShBatchThreads] = direction.y;
	base[2 * kShBatchThreads] = direction.z;
	base[3 * kShBatchThreads] = gradient.x;
	base[4 * kShBatchThreads] = gradient.y;
	base[5 * kShBatchThreads] = gradient.z;
}

__device__ __forceinline__ const float* shBatchStageBase(const float* stage, int staged)
{
	return stage + staged * 6 * kShBatchThreads + threadIdx.x;
}

__device__ __forceinline__ vec3 stagedDirection(const float* base)
{
	return vec3(base[0], base[kShBatchThreads], base[2 * kShBatchThreads]);
}

__device__ __forceinline__ vec3 stagedGradient(const float* base)
{
	return vec3(base[3 * kShBatchThreads], base[4 * kShBatchThreads], base[5 * kShBatchThreads]);
}

template<int B>
__device__ __forceinline__ vec3 shRestGradient(const int k,
	const ShDirection (&direction)[kRegisterViews], const vec3 (&gradient)[kRegisterViews],
	const unsigned int views, const float* __restrict__ stage)
{
	vec3 g(0.f);
	#pragma unroll
	for (int v = 0; v < (B < kRegisterViews ? B : kRegisterViews); ++v)
		if (viewVisible(views, v))
			g += shRestBasis(k, direction[v]) * gradient[v];
	#pragma unroll
	for (int v = kRegisterViews; v < B; ++v)
	{
		if (viewVisible(views, v))
		{
			const float* base = shBatchStageBase(stage, v - kRegisterViews);
			g += shRestBasis(k, ShDirection(stagedDirection(base))) * stagedGradient(base);
		}
	}
	return g;
}

template<int B, bool AccumulateOnly>
__device__ __forceinline__ void shAdamStepGaussian(const ShAdamState& sh, const int idx, const int degree,
	const vec3 (&direction)[kRegisterViews], const vec3 (&gradient)[kRegisterViews], const unsigned int views,
	const float* __restrict__ stage,
	const float step_size, const float inv_bias_correction2_sqrt, const unsigned int step, const AdamStep& loss, bool previous)
{
	if (degree <= 0) return;
	const int coefficients = shRestCoefficients(degree);
	bool active = views != 0u || previous;
    if (AccumulateOnly || loss.partial) {
        if (views) {
            const ShDirection d[kRegisterViews] = {ShDirection(direction[0]), ShDirection(direction[1])};
            const auto accumulate = [&](int k) {
                const vec3 g = shRestGradient<B>(k, d, gradient, views, stage);
                auto& dst = loss.batch_sh[k * sh.gaussian_count + idx];
                const float3 prior = previous ? dst : float3{};
                dst = {prior.x + g.x, prior.y + g.y, prior.z + g.z};
            };
            if constexpr (AccumulateOnly)
                forEachRestCoefficient(degree, accumulate);
            else
                for (int k = 0; k < coefficients; ++k) accumulate(k);
        }
        return;
    }
	// An auxiliary SH gradient can be the only update for this splat.
	if (!active && loss.aux_sh && idx < sh.gaussian_count) {
		const float* row = loss.aux_sh + 3 * idx * loss.aux_sh_stride;
		for (int j = 0; j < 3 * coefficients && !active; ++j)
			active = row[j] != 0.f;
	}
	if (!__any_sync(kFullMask, active)) return;
	const int lane = (int)(threadIdx.x & 31);
	unsigned int* const moment_exponents = shStateExponentWords(sh.exponents, idx) + 1 + lane;
	unsigned int* const param_exponents =
		reinterpret_cast<unsigned int*>(recordRow<kShRestRows>(sh.param, kShRestValues, idx)) + lane;
	const unsigned int moment_exponent_words = lane < coefficients ? *moment_exponents : 0u;
	unsigned int next_moment_exponent_words = moment_exponent_words;
	const unsigned int param_exponent_words = lane < coefficients ? *param_exponents : 0u;
	unsigned int next_param_exponent_words = param_exponent_words;
	const ShDirection d[kRegisterViews] = {ShDirection(direction[0]), ShDirection(direction[1])};
	const float moment2_weight = ADAM::e4m3::meanSquareMomentWeight(sh.beta2);
	#pragma unroll 1
	for (int k = 0; k < coefficients; ++k)
	{
		const ShCoefficientRecord old = shLoadCoefficient(sh, idx, k);
		const vec3 g = shRestGradient<B>(k, d, gradient, views, stage);
		float gradients[3] = {g.x, g.y, g.z};
        if (previous) {
            const float3 prior = loss.batch_sh[k * sh.gaussian_count + idx];
            gradients[0] += prior.x;
            gradients[1] += prior.y;
            gradients[2] += prior.z;
        }
        const unsigned exponents = __shfl_sync(kFullMask, param_exponent_words, k);
        if (active) {
            for (int c=0; c<3; ++c) {
                const int j = 3*(idx*loss.aux_sh_stride+k)+c;
                const auto code = c == 2 ? old.blue : unpackShRedGreen(old.red_green, c);
                const float value = float(code) * shRestScale(exponents, c);
                gradients[c] += loss.sh_reg * value + (loss.aux_sh ? loss.aux_sh[j] : 0.f);
            }
        }
		shAdamStepCoefficient(sh, idx, k, old, gradients, step_size, inv_bias_correction2_sqrt, step, moment2_weight,
			active, moment_exponent_words, next_moment_exponent_words, param_exponent_words, next_param_exponent_words);
	}
	if (next_moment_exponent_words != moment_exponent_words)
		*moment_exponents = next_moment_exponent_words;
	if (next_param_exponent_words != param_exponent_words)
		*param_exponents = next_param_exponent_words;
}

__device__ __forceinline__ float loadEmaResidual(const EmaResidual* residual)
{
	return __half2float(*residual);
}

struct AdamBias {
    float step_multiplier, inv_sqrt;
};

__device__ __forceinline__ AdamBias gaussianBias(const AdamStep& step, unsigned start)
{
    const AdamBias global{1.f, step.inv_bias_correction2_sqrt};
    if (start <= step.moments_zeroed_step || start >= step.adam_step) return global;
    const unsigned age = step.adam_step - start;
    const unsigned global_age = step.adam_step - step.moments_zeroed_step;
    const float log_b1 = __log2f(step.beta1);
    const float multiplier = (1.f - exp2f(global_age * log_b1)) / (1.f - exp2f(age * log_b1));
    return {multiplier, rsqrtf(1.f - exp2f(age * __log2f(step.beta2)))};
}

// Both geometry updates use the same pre-step state and bias clock.
struct GeometryBias {
    float inv1, inv2;
};

__device__ __forceinline__ GeometryBias geometryBias(unsigned age)
{
    return {1.f / (1.f - powf(GeometryAdam::beta1, float(age))),
            1.f / (1.f - powf(GeometryAdam::beta2, float(age)))};
}

__device__ __forceinline__ float geometryDelta(float2& mv, float first, float gradient, float den,
                                                float lr, GeometryBias bias)
{
    constexpr float b1 = GeometryAdam::beta1, b2 = GeometryAdam::beta2;
    mv.x = b1*mv.x + (1.f-b1)*first;
    mv.y = b2*mv.y + (1.f-b2)*gradient*gradient*den*den;
    return lr * bias.inv1 * mv.x / (sqrtf(mv.y * bias.inv2) + GeometryAdam::eps);
}

__device__ __forceinline__ void positionAdamStep(const AdamStep& step, int idx, const vec3& gradient,
                                                float3 numerator, float radius, GeometryBias bias)
{
    const float den = step.reg.scale_agnostic ? .6f * radius : 1.f;
    const float first[] = {numerator.x, numerator.y, numerator.z};
    #pragma unroll
    for (int c = 0; c < 3; ++c) {
        const int k = 3*idx + c;
        float2 mv = step.position_moments[k];
        if (first[c] == 0.f && gradient[c] == 0.f && mv.x == 0.f && mv.y == 0.f) continue;
        step.xyz_param[k] -= geometryDelta(mv, first[c], gradient[c], den, step.xyz_step, bias);
        step.position_moments[k] = mv;
    }
}

__device__ __forceinline__ void scaleAdamStep(const AdamStep& step, int idx, const vec3& gradient,
                                             GeometryBias bias, float2 hinge, float shrink)
{
    #pragma unroll
    for (int c=0; c<3; ++c) {
        const int k = 3*idx+c;
        float2 mv = step.scale_moments[k];
        float g = gradient[c];
        if (g == 0.f && mv.x == 0.f && mv.y == 0.f && hinge.x == 0.f && shrink == 0.f) {
            if (isfinite(step.max_log_scale))
                step.scale_param[k] = fminf(step.scale_param[k], step.max_log_scale);
            continue;
        }
        const float old = step.scale_param[k];
        if (hinge.x > 0.f)
            g += hinge.x * __expf(2.f*(old-hinge.y)) * (sqrtf(mv.y*bias.inv2) + GeometryAdam::eps);
        const float delta = geometryDelta(mv, g, g, 1.f, step.scale_step, bias);
        step.scale_moments[k] = mv;
        const float next = old - delta - shrink;
        storeParamIfChanged(step.scale_param[k], old, isfinite(step.max_log_scale) ? fminf(next, step.max_log_scale) : next);
    }
}

__device__ __forceinline__ void rotationAdamStep(const AdamStep& step, int idx, vec4 q, vec4 g, GeometryBias bias)
{
    g -= q * (q.x*g.x + q.y*g.y + q.z*g.z + q.w*g.w);
    const float grad[] = {g.x,g.y,g.z,g.w};
    float next[] = {q.x,q.y,q.z,q.w};
    #pragma unroll
    for (int c = 0; c < 4; ++c) {
        const int k = 4*idx + c;
        float2 mv = step.rotation_moments[k];
        next[c] -= geometryDelta(mv, grad[c], grad[c], 1.f, step.rotation_step, bias);
        step.rotation_moments[k] = mv;
    }
    storeRotation(reinterpret_cast<vec4*>(step.rotation_param), idx,
                  activateRotation({next[0],next[1],next[2],next[3]}));
}

__device__ __forceinline__ void opacityAdamStep(const AdamStep& step, int idx, float g, GeometryBias bias)
{
    float2 mv = step.opacity_moments[idx];
    if (g == 0.f && mv.x == 0.f && mv.y == 0.f) return;
    step.opacity_param[idx] -= geometryDelta(mv, g, g, 1.f, step.opacity_step, bias);
    step.opacity_moments[idx] = mv;
}

__device__ __forceinline__ void dcAdamStepGaussian(const AdamStep& step, const AdamBias bias, const int idx, const int gaussian_count,
	const float (&gradients)[3], const bool update, const unsigned int update_mask)
{
	if (update_mask == 0u)
		return;
	unsigned int* const state = step.dc_only ? step.sh_state + idx : shStateRow(step.sh_state, 0, idx) + (threadIdx.x & 31);
	unsigned int* const exponent_address = shStateExponentWords(step.sh_exponents, idx);
	const unsigned int exponents = *exponent_address;
	float delta[3];
	const bool live = idx < gaussian_count;
	const unsigned int next_exponents = ADAM::e4m3::sharedSecondMomentStep(step.dc_param + idx * 3ll,
		state, live ? *state : 0u, exponents, gradients, live, update, step.beta1,
		step.beta2, ADAM::e4m3::meanSquareMomentWeight(step.beta2), step.dc_eps, step.dc_step * bias.step_multiplier,
		bias.inv_sqrt, step.adam_step, idx, kAdamStreamDc, delta);
	if ((threadIdx.x & 31) == 0 && next_exponents != exponents)
		*exponent_address = next_exponents;
}
