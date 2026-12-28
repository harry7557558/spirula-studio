#pragma once
#include <cstddef>
#include <cstdint>
#include <cuda_runtime_api.h>

namespace launch_graph { class List; }

namespace radix_sort {

using KeyT = uint64_t;
using OffsetT = int;
using AtomicOffsetT = int;

enum class Scratch { Fresh, Reused };

void sortKeys(void* d_temp, Scratch scratch, const KeyT* d_keys_in, KeyT* d_keys_out, KeyT* d_keys_spare,
	unsigned int cap, const unsigned int* d_count, int begin_bit, int end_bit, cudaStream_t stream);

constexpr int kRadixBits = 8;
constexpr int kRadixDigits = 1 << kRadixBits;
constexpr int kMaxPasses = (64 + kRadixBits - 1) / kRadixBits;
constexpr int kTileItems = 4096;
constexpr unsigned int kMaxItems = ((1u << 28) - 1) / kTileItems * kTileItems;

enum { kStateEpoch = 0, kStateRows = 1, kStateClean = 2, kStateWords = 3 };

struct TempLayout
{
	size_t off_bins, off_done, off_state, off_lookback, lookback_bytes, total;
};

inline constexpr size_t alignUp(size_t x, size_t a) { return (x + a - 1) / a * a; }

inline constexpr size_t onesweepBlocks(unsigned int capacity)
{
	return ((size_t)capacity + kTileItems - 1) / kTileItems;
}

constexpr size_t kScratchAlignment = 256;
static_assert(kScratchAlignment % 16 == 0);

inline constexpr TempLayout layout(unsigned int cap, int num_passes)
{
	const size_t blocks = onesweepBlocks(cap);
	TempLayout L{};
	size_t o = 0;
	L.off_bins = o;     o = alignUp(o + (size_t)kMaxPasses * kRadixDigits * sizeof(OffsetT), kScratchAlignment);
	L.off_done = o;
	L.off_state = L.off_done + sizeof(unsigned int);
	o = alignUp(L.off_state + kStateWords * sizeof(unsigned int), kScratchAlignment);
	L.lookback_bytes = alignUp(blocks * kRadixDigits * sizeof(AtomicOffsetT), kScratchAlignment);
	L.off_lookback = o; o = alignUp(o + (size_t)num_passes * L.lookback_bytes, kScratchAlignment);
	L.total = o + kScratchAlignment;
	return L;
}

constexpr int passes(int begin_bit, int end_bit) { return (end_bit - begin_bit + kRadixBits - 1) / kRadixBits; }
inline size_t tempBytes(unsigned int cap, int num_passes) { return layout(cap, num_passes).total; }

struct TempStorage
{
	OffsetT* bins;
	AtomicOffsetT* lookback;
	unsigned int* done;
	unsigned int* state;
};

inline TempStorage bindTempStorage(void* temp, const TempLayout& layout)
{
	char* base = reinterpret_cast<char*>(alignUp(reinterpret_cast<size_t>(temp), 128));
	return {reinterpret_cast<OffsetT*>(base + layout.off_bins),
		reinterpret_cast<AtomicOffsetT*>(base + layout.off_lookback),
		reinterpret_cast<unsigned int*>(base + layout.off_done),
		reinterpret_cast<unsigned int*>(base + layout.off_state)};
}

struct ClearPlan
{
	unsigned int* base;
	unsigned int head_words;
	unsigned int lookback_offset_words;
	unsigned int stride_words;
	unsigned int digit_words;
	int num_passes;
	unsigned int* state;
};

struct SortScratch
{
	TempLayout layout;
	TempStorage storage;
	int num_passes;
};

inline SortScratch bindScratch(void* temp, unsigned int cap, int begin_bit, int end_bit)
{
	const int num_passes = passes(begin_bit, end_bit);
	const TempLayout L = layout(cap, num_passes);
	return {L, bindTempStorage(temp, L), num_passes};
}

inline ClearPlan clearPlan(const SortScratch& scratch)
{
	const auto& [L, storage, num_passes] = scratch;
	return {reinterpret_cast<unsigned int*>(storage.bins),
		(unsigned int)((L.off_state - L.off_bins) / sizeof(unsigned int)),
		(unsigned int)((L.off_lookback - L.off_bins) / sizeof(unsigned int)),
		(unsigned int)(L.lookback_bytes / sizeof(unsigned int)),
		(unsigned int)(kRadixDigits * sizeof(AtomicOffsetT) / sizeof(unsigned int)), num_passes, storage.state};
}

void record(launch_graph::List& list, const SortScratch& scratch, const KeyT* d_keys_in, KeyT* d_keys_out,
	KeyT* d_keys_spare, unsigned int cap, const unsigned int* d_count, int begin_bit, int end_bit);

void loadRecordKernels();
void loadSortKeysKernels();

}
