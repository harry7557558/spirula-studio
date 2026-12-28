#pragma once

#include <cstddef>
#include <cuda_runtime.h>
#include <functional>

class SimpleKNN
{
public:
	static void knn(int P, const float3* points, float* meanDists,
		const std::function<char*(size_t)>& allocate_scratch, cudaStream_t stream, bool four_neighbors);
};
