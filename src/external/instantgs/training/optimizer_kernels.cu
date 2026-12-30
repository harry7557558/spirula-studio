#include "training/adam.cuh"

namespace
{
template<int N>
__device__ __forceinline__ void commitEmaGaussian(float* __restrict__ param,
	const EmaResidual* __restrict__ residual, const long long gaussian, const float weight)
{
	#pragma unroll
	for (int k = 0; k < N; ++k)
	{
		const long long index = gaussian * N + k;
		const float delta = loadEmaResidual(residual + index);
		if (delta != 0.f)
			param[index] = fmaf(weight, delta, param[index]);
	}
}

template<int N>
__device__ __forceinline__ void rescaleEmaGaussian(EmaResidual* __restrict__ residual, const long long gaussian,
	const float weight)
{
	#pragma unroll
	for (int k = 0; k < N; ++k)
	{
		EmaResidual* value = residual + gaussian * N + k;
		*value = __float2half_rn(loadEmaResidual(value) * weight);
	}
}

constexpr int kEmaThreads = 256;
__global__ void __launch_bounds__(kEmaThreads) commitEmaCUDA(float* __restrict__ opacity,
	float* __restrict__ scaling, const EmaResidual* __restrict__ residual_opacity,
	const EmaResidual* __restrict__ residual_scaling, const long long gaussian_count, const float weight)
{
	const long long gaussian = (long long)cg::this_grid().thread_rank();
	if (gaussian >= gaussian_count)
		return;
	commitEmaGaussian<1>(opacity, residual_opacity, gaussian, weight);
	commitEmaGaussian<3>(scaling, residual_scaling, gaussian, weight);
}

__global__ void __launch_bounds__(kEmaThreads) rescaleEmaCUDA(EmaResidual* __restrict__ residual_opacity,
	EmaResidual* __restrict__ residual_scaling, const long long gaussian_count, const float weight)
{
	const long long gaussian = (long long)cg::this_grid().thread_rank();
	if (gaussian >= gaussian_count)
		return;
	rescaleEmaGaussian<1>(residual_opacity, gaussian, weight);
	rescaleEmaGaussian<3>(residual_scaling, gaussian, weight);
}
}

void ADAM::commitEma(float* opacity, float* scaling, const EmaResidual* residual_opacity,
	const EmaResidual* residual_scaling, long long gaussian_count, float weight, cudaStream_t stream)
{
	const int blocks = (int)blocksFor(gaussian_count, kEmaThreads);
	launch_graph::launchKernel(stream, commitEmaCUDA, blocks, kEmaThreads, 0, opacity, scaling,
		residual_opacity, residual_scaling, gaussian_count, weight);
}

void ADAM::rescaleEma(EmaResidual* residual_opacity, EmaResidual* residual_scaling, long long gaussian_count,
	float weight, cudaStream_t stream)
{
	const int blocks = (int)blocksFor(gaussian_count, kEmaThreads);
	launch_graph::launchKernel(stream, rescaleEmaCUDA, blocks, kEmaThreads, 0, residual_opacity, residual_scaling,
		gaussian_count, weight);
}

void ADAM::loadEmaKernels()
{
	loadKernels("EMA kernel load", commitEmaCUDA, rescaleEmaCUDA);
}
