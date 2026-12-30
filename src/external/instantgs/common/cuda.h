#pragma once
#include "common/formats.h"
#include <cuda_fp16.h>
#include <cuda_runtime.h>
#include <atomic>
#include <stdexcept>
#include <string>
#include <thread>

inline void requireCuda(cudaError_t status, const char* operation)
{
	if (status != cudaSuccess)
		throw std::runtime_error(std::string(operation) + ": " + cudaGetErrorString(status));
}

// Returns once the stream published the word; throws if the stream idles without it.
template <typename Arrived>
void waitForMappedWord(cudaStream_t stream, const Arrived& arrived, const char* what)
{
	unsigned int spins = 0;
	while (!arrived())
	{
		if ((++spins & 0xFFFFu) == 0u)
		{
			const cudaError_t status = cudaStreamQuery(stream);
			if (status != cudaErrorNotReady)
			{
				requireCuda(status, what);
				std::atomic_thread_fence(std::memory_order_acquire);
				if (!arrived())
					throw std::runtime_error(std::string(what) + ": stream idle before the word was written");
				return;
			}
		}
		std::this_thread::yield();
	}
	std::atomic_thread_fence(std::memory_order_acquire);
}

template <typename... Kernels>
void loadKernels(const char* load, Kernels... kernels)
{
	cudaFuncAttributes attributes;
	(requireCuda(cudaFuncGetAttributes(&attributes, kernels), load), ...);
}

struct LoadScratch
{
	char* bytes;
	size_t size;
	cudaStream_t stream;
};

template <typename SizedLaunch>
void loadByLaunch(const char* load, const LoadScratch& scratch, size_t item_bytes, const SizedLaunch& launch)
{
	size_t temp_bytes = 0;
	requireCuda(launch(nullptr, temp_bytes), load);
	requireCuda(item_bytes + temp_bytes <= scratch.size ? cudaSuccess : cudaErrorMemoryAllocation, load);
	requireCuda(launch(scratch.bytes + item_bytes, temp_bytes), load);
}

inline int multiprocessorCount(int device)
{
	int count = 0;
	requireCuda(cudaDeviceGetAttribute(&count, cudaDevAttrMultiProcessorCount, device), "SM count query");
	return count;
}

inline int multiprocessorCount()
{
	int device = 0;
	requireCuda(cudaGetDevice(&device), "current device query");
	return multiprocessorCount(device);
}

inline int requireResidentBlocks(int blocks, const char* operation)
{
	if (blocks <= 0)
		throw std::runtime_error(std::string(operation) + ": resident blocks must be at least 1, got "
			+ std::to_string(blocks));
	return blocks;
}

template <typename Kernel>
int residentGrid(Kernel kernel, int block_threads, const char* operation)
{
	int per_sm = 0;
	requireCuda(cudaOccupancyMaxActiveBlocksPerMultiprocessor(&per_sm, kernel, block_threads, 0), operation);
	return multiprocessorCount() * requireResidentBlocks(per_sm, operation);
}

struct vec3;
struct vec4;

template <int N>
struct CameraImageIndicesOf
{
	int index[N];
	CameraImageIndicesOf() = default;
	explicit CameraImageIndicesOf(const CameraImageIndices& r)
	{
		for (int i = 0; i < N; ++i)
			index[i] = r.index[i];
	}
};
template <int B>
using CameraImageIndicesFor = CameraImageIndicesOf<(B <= 4 ? 4 : kMaxBatchViews)>;

template <typename T>
__host__ __device__ __forceinline__ T exponentBlockFirstGaussian(const T index)
{
	return index & ~static_cast<T>(kExponentBlockGaussians - 1);
}

template <typename T>
__host__ __device__ __forceinline__ T wholeExponentBlocks(const T gaussian_count)
{
	return exponentBlockFirstGaussian(gaussian_count + static_cast<T>(kExponentBlockGaussians - 1));
}

template <typename T>
__host__ __device__ __forceinline__ T visibilityWords(const T gaussian_count)
{
	return (gaussian_count + 31) >> 5;
}

template <typename T>
inline T blocksFor(const T n, const int threads)
{
	return (n + threads - 1) / threads;
}

__host__ __device__ __forceinline__ unsigned int pcgHash(const unsigned int input)
{
	const unsigned int state = input * 747796405u + 2891336453u;
	const unsigned int word = ((state >> ((state >> 28u) + 4u)) ^ state) * 277803737u;
	return (word >> 22u) ^ word;
}

namespace ADAM::main_groups
{
constexpr int kMaxComponents = 4;

// Bytes of a block's exponent record: one signed byte per component for moment1, then for the root.
static_assert(kGroupExponentBytes == 2 * kMaxComponents, "a record holds both moments' component exponents");

__host__ __device__ __forceinline__ long long recordOffset(const long long block_first_gaussian)
{
	return block_first_gaussian / kExponentBlockGaussians * kGroupExponentBytes;
}
}
