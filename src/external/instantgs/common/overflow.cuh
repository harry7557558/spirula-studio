#pragma once
#include "common/overflow.h"
#include <cuda_runtime.h>

namespace pair_overflow
{
static __constant__ const unsigned int* c_overflow_flag = nullptr;
static __constant__ unsigned int* c_capacity_fault = nullptr;

template <int N> struct TranslationUnit;

template <int N = 0>
__device__ __forceinline__ bool overflowed()
{
	static_assert(TranslationUnit<N>::registered,
		"a file whose kernels test the pair overflow flag must state REGISTER_PAIR_OVERFLOW_TU");
	const unsigned int* const w = c_overflow_flag;
	return w != nullptr && *w != 0u;
}

static __device__ __noinline__ void recordCapacityFault(const CapacityFault site)
{
	unsigned int* const w = c_capacity_fault;
	if (w != nullptr)
	{
		*reinterpret_cast<volatile unsigned int*>(w) = site;
		__threadfence_system();
	}
}

static inline cudaError_t bindTranslationUnit(const unsigned int* overflow_flag, unsigned int* capacity_fault_word)
{
	const auto flag = cudaMemcpyToSymbol(c_overflow_flag, &overflow_flag, sizeof(overflow_flag));
	const auto fault = cudaMemcpyToSymbol(c_capacity_fault, &capacity_fault_word, sizeof(capacity_fault_word));
	return flag != cudaSuccess ? flag : fault;
}

}

#define REGISTER_PAIR_OVERFLOW_TU \
	template <int N> struct pair_overflow::TranslationUnit { static constexpr bool registered = true; }; \
	static const bool pair_overflow_registered = \
		(pair_overflow::translationUnits().push_back(&pair_overflow::bindTranslationUnit), true);
