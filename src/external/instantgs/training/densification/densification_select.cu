#include "training/densification/densification_kernels.h"
#include "common/cuda.cuh"
#include <cub/device/device_scan.cuh>
#include <cub/device/device_select.cuh>
#include <cub/iterator/counting_input_iterator.cuh>

__global__ void __launch_bounds__(kReadbackThreads)
eventReadbackCUDA(const int64_t* __restrict__ dev, const int words,
	int64_t* mapped, const unsigned int seq)
{
	if (threadIdx.x != 0)
		return;
	for (int w = 0; w < words; ++w)
		reinterpret_cast<volatile int64_t*>(mapped)[w] = dev[w];
	__threadfence_system();
	reinterpret_cast<volatile unsigned int*>(mapped + kReadbackWords)[0] = seq;
}

struct KeepGaussian
{
	const bool* pruned;
	__host__ __device__ __forceinline__ bool operator()(const int64_t gaussian) const { return !pruned[gaussian]; }
};

void loadEventReadbackKernel()
{
	cudaFuncAttributes attributes;
	requireCuda(cudaFuncGetAttributes(&attributes, eventReadbackCUDA), "eventReadbackCUDA attributes");
}

void launchEventReadback(const int64_t* dev, int words, int64_t* mapped, unsigned int seq, cudaStream_t stream)
{
	launch_graph::launchKernel(stream, eventReadbackCUDA, 1, kReadbackThreads, 0, dev, words, mapped, seq);
}

cudaError_t flaggedGaussians(void* scratch, size_t& bytes, bool* flags, int64_t* gaussians, int64_t* count,
	int n, cudaStream_t stream)
{
	return cub::DeviceSelect::Flagged(scratch, bytes, cub::CountingInputIterator<int64_t>(0), flags, gaussians, count,
		n, stream);
}

cudaError_t unprunedGaussians(void* scratch, size_t& bytes, const bool* flags, int64_t* gaussians, int64_t* count,
	int n, cudaStream_t stream)
{
	const KeepGaussian keep{flags};
	const cub::CountingInputIterator<int64_t> iota(0);
	return cub::DeviceSelect::If(scratch, bytes, iota, gaussians, count, n, keep, stream);
}

cudaError_t exclusiveChildSum(void* scratch, size_t& bytes, int64_t* repeats, int64_t* starts, int n, cudaStream_t stream)
{
	return cub::DeviceScan::ExclusiveSum(scratch, bytes, repeats, starts, n, stream);
}

void loadEventSelectionKernels(const DensityEventKinds& events, const LoadScratch& scratch)
{
	struct Item
	{
		int64_t gaussian, count, repeats, starts;
		bool flag;
	};
	Item* const item = reinterpret_cast<Item*>(scratch.bytes);
	if (events.anyStructure() || events.anyLongAxis())
		loadByLaunch("flagged Gaussian selection load", scratch, sizeof(Item), [&](void* temp, size_t& bytes) {
			return flaggedGaussians(temp, bytes, &item->flag, &item->gaussian, &item->count, 1, scratch.stream);
		});
	if (events.opacity_prune)
		loadByLaunch("unpruned Gaussian selection load", scratch, sizeof(Item), [&](void* temp, size_t& bytes) {
			return unprunedGaussians(temp, bytes, &item->flag, &item->gaussian, &item->count, 1, scratch.stream);
		});
	if (events.anyStructure())
		loadByLaunch("split child sum load", scratch, sizeof(Item), [&](void* temp, size_t& bytes) {
			return exclusiveChildSum(temp, bytes, &item->repeats, &item->starts, 1, scratch.stream);
		});
}
