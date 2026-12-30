#pragma once
#include "training/storage/storage_kernels.h"
#include "common/cuda.cuh"

namespace STORAGE
{
__host__ __device__ __forceinline__ int probeWindows(const int probe_words)
{
	return zeroWindowCount(probe_words * 4, 12);
}

__device__ __forceinline__ void zeroWindow16(const uintptr_t begin, const uintptr_t end, const unsigned int w)
{
	const uintptr_t base = (begin & ~uintptr_t(15)) + ((uintptr_t)w << 4);
	if (base >= end) return;
	uintptr_t lo = base < begin ? begin : base;
	const uintptr_t hi = base + 16 < end ? base + 16 : end;
	if (lo == base && hi == base + 16)
	{
		*reinterpret_cast<uint4*>(base) = make_uint4(0u, 0u, 0u, 0u);
		return;
	}
	while (lo < hi)
	{
		if ((lo & 7) == 0 && hi - lo >= 8) { *reinterpret_cast<unsigned long long*>(lo) = 0ull; lo += 8; }
		else if ((lo & 3) == 0 && hi - lo >= 4) { *reinterpret_cast<unsigned int*>(lo) = 0u; lo += 4; }
		else if ((lo & 1) == 0 && hi - lo >= 2) { *reinterpret_cast<unsigned short*>(lo) = 0; lo += 2; }
		else { *reinterpret_cast<unsigned char*>(lo) = 0; lo += 1; }
	}
}
}
