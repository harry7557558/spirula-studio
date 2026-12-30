// Modified for Spirula Studio. See README.md for the integration and upstream revision.
#pragma once
#include <vector>
#include <cuda_runtime_api.h>

namespace pair_overflow
{
enum CapacityFault : unsigned int { kNoCapacityFault = 0u };

using BindTranslationUnit = cudaError_t (*)(const unsigned int*, unsigned int*);
inline std::vector<BindTranslationUnit>& translationUnits()
{
	static std::vector<BindTranslationUnit> bound;
	return bound;
}

inline cudaError_t bindAllTranslationUnits(const unsigned int* overflow_flag,
	unsigned int* capacity_fault_word) noexcept
{
	cudaError_t first = cudaSuccess;
	for (const BindTranslationUnit bind_translation_unit : translationUnits()) {
		const auto status = bind_translation_unit(overflow_flag, capacity_fault_word);
		if (first == cudaSuccess)
			first = status;
	}
	return first;
}
}
