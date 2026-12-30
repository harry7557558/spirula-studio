#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <deque>
#include <memory>
#include "common/batch.h"
#include "common/cuda.h"
#include "common/radix_sort.h"
#include "rasterizer/rasterizer.h"

namespace pair_capacity
{
struct ReadbackSlot
{
	unsigned int* mapped_count;
	unsigned int* d_counter;
	unsigned int* mapped_ready;
	unsigned int ready_seq;
	unsigned int* overflow_flag;
	unsigned int cap;
	const unsigned* projected = nullptr;
	unsigned* mapped_projected = nullptr;
};

struct PairCountTracker
{
	static constexpr double kFactor = 1.25;
	static constexpr unsigned int kSaturatedCapacity = 4000000000u;

	static constexpr int kSlots = 64;

	unsigned int* pinned = nullptr;
	unsigned int* dev_pinned = nullptr;
	unsigned int* pinned_ready = nullptr;
	unsigned int* dev_pinned_ready = nullptr;
	struct Slot
	{
		unsigned int ready_at = 0u;
		cudaStream_t stream = nullptr;
		unsigned int cap = 0u;
		int P = 0;
		int64_t call = 0;
		bool pending = false, due = false, overflowed = false;
	};
	Slot slots[kSlots] = {};
	const unsigned int* zeroed_counter = nullptr;
	int due_count = 0;
	int64_t head = 0, tail = 0;

	double ratio_max = 0.0;
	unsigned int cap_run = 0;
	int tiles_valid = 0;
	int tiles_seeding = 0;
	int64_t seeds_at_size = 0;
	double size_ratio_max = 0.0;
	int64_t calls = 0;

	void init()
	{
		if (pinned != nullptr) return;
		void* h = nullptr;
		requireCuda(cudaHostAlloc(&h, (3 * kSlots + 1) * sizeof(unsigned int), cudaHostAllocMapped),
			"pair count slot allocation");
		std::unique_ptr<void, decltype(&cudaFreeHost)> allocation(h, &cudaFreeHost);
		void* d = nullptr;
		requireCuda(cudaHostGetDevicePointer(&d, h, 0), "pair count slot mapping");

		auto* words = static_cast<unsigned int*>(h);
		auto* device_words = static_cast<unsigned int*>(d);
		std::fill_n(words + kSlots, kSlots, 0u);
		dev_pinned = device_words;
		dev_pinned_ready = device_words + kSlots;
		pinned_ready = words + kSlots;
		pinned = static_cast<unsigned int*>(allocation.release());
	}
	int64_t pending() const { return head - tail; }

	bool sentinelReady(int slot) const
	{
		return *reinterpret_cast<volatile unsigned int*>(pinned_ready + slot) == slots[slot].ready_at;
	}
	void waitSentinel(int slot)
	{
		waitForMappedWord(slots[slot].stream, [&] { return sentinelReady(slot); }, "pair count readback");
	}

	void grow(double want_pairs, int tiles)
	{
		const double want = std::max(want_pairs, (double)tiles);
		const unsigned int w = want >= kSaturatedCapacity ? kSaturatedCapacity : (unsigned int)std::ceil(want);
		if (w > cap_run) cap_run = w;
	}

	bool consume(int64_t idx)
	{
		const int slot = (int)(idx % kSlots);
		const unsigned int count = *reinterpret_cast<volatile unsigned int*>(pinned + slot);
		slots[slot].pending = false;
		const bool overflow = count > slots[slot].cap;
		slots[slot].overflowed = overflow;
		ratio_max = std::max(ratio_max, (double)count / (double)slots[slot].P);
		return overflow;
	}
	void consumeDue(bool keep_last)
	{
		for (int64_t idx = tail; due_count > 0 && idx < head; ++idx)
		{
			const int slot = (int)(idx % kSlots);
			if (!slots[slot].due || (keep_last && slots[slot].call == calls))
				continue;
			slots[slot].due = false;
			--due_count;
			waitSentinel(slot);
			consume(idx);
		}
	}
	void poll(bool block)
	{
		consumeDue(!block);
		while (tail < head)
		{
			const int slot = (int)(tail % kSlots);
			if (!slots[slot].pending) { ++tail; continue; }
			if (slots[slot].due) break;
			if (!sentinelReady(slot))
			{
				if (!block) break;
				waitSentinel(slot);
			}
			consume(tail);
			++tail;
		}
	}
	unsigned int planCapacity(int P, int tiles)
	{
		init();
		poll(pending() >= kSlots - 1);
		++calls;
		if (P <= 0 || tiles <= 0 || tiles > tiles_valid) return 0u;
		grow(kFactor * ratio_max * (double)P, tiles);
		return cap_run <= radix_sort::kMaxItems ? cap_run : 0u;
	}
	int claimReadback(unsigned int* d_counter, unsigned int cap, int P, cudaStream_t stream,
		ReadbackSlot& rb, unsigned int* overflow_flag)
	{
		const int slot = (int)(head % kSlots);
		if (slots[slot].pending)
		{
			waitSentinel(slot);
			consume(head - kSlots);
		}
		slots[slot].ready_at = (unsigned int)(head + 1);
		*reinterpret_cast<volatile unsigned int*>(pinned_ready + slot) = 0u;
		slots[slot].stream = stream;
		rb = {dev_pinned + slot, d_counter, dev_pinned_ready + slot, slots[slot].ready_at, overflow_flag, cap};
		rb.mapped_projected = dev_pinned + 2*kSlots + slot;
		zeroed_counter = d_counter;
		slots[slot].cap = cap;
		slots[slot].P = P;
		slots[slot].call = calls;
		slots[slot].pending = true;
		slots[slot].overflowed = false;
		return (int)head++;
	}
	bool consumeRender(int64_t idx)
	{
		const int slot = (int)(idx % kSlots);
		if (!slots[slot].pending)
			return slots[slot].overflowed;
		waitSentinel(slot);
		return consume(idx);
	}
	bool consumeTraining(int64_t idx, bool discard)
	{
		const int slot = (int)(idx % kSlots);
		if (!slots[slot].pending)
			return !discard && slots[slot].overflowed;
		if (slots[slot].due) { slots[slot].due = false; --due_count; }
		waitSentinel(slot);
		if (discard)
		{
			slots[slot].pending = false;
			return false;
		}
		return consume(idx);
	}
	bool peekTraining(int64_t idx)
	{
		const int slot = (int)(idx % kSlots);
		if (!slots[slot].pending)
			return slots[slot].overflowed;
		waitSentinel(slot);
		return *reinterpret_cast<volatile unsigned int*>(pinned + slot) > slots[slot].cap;
	}
	void markDue(int64_t idx)
	{
		const int slot = (int)(idx % kSlots);
		if (slots[slot].pending && !slots[slot].due)
		{
			slots[slot].due = true;
			++due_count;
		}
	}
	void learnExactCount(unsigned int exact_count, int P, int tiles)
	{
		consumeDue(false);
		const bool new_size = tiles > tiles_valid;
		if (tiles != tiles_seeding) { tiles_seeding = tiles; seeds_at_size = 0; size_ratio_max = 0.0; }
		++seeds_at_size;
		const double ratio = (double)exact_count / (double)P;
		const bool converged = seeds_at_size > 1 && ratio <= size_ratio_max;
		size_ratio_max = std::max(size_ratio_max, ratio);
		if (new_size) ratio_max = size_ratio_max;
		ratio_max = std::max(ratio_max, ratio);
		grow(kFactor * (double)exact_count, tiles);
		if (new_size && converged) tiles_valid = tiles;
	}
	void discardPending()
	{
		for (auto& slot : slots)
			slot = {};
		tail = head;
		due_count = 0;
	}
	void resetScene()
	{
		discardPending();
		zeroed_counter = nullptr;
		ratio_max = 0.0;
		cap_run = 0;
		tiles_valid = 0;
		tiles_seeding = 0;
		seeds_at_size = 0;
		size_ratio_max = 0.0;
		calls = 0;
	}
	void drain()
	{
		if (pinned != nullptr) poll(true);
	}
};

struct TrainingSlot { PairCountTracker& tracker; int64_t idx, call; };
struct PairReplayState
{
	// Alternating pass sizes must converge independently during capacity warmup.
	PairCountTracker by_views[kMaxBatchViews];
	unsigned int* overflow_flag = nullptr;
	unsigned int* capacity_fault_host = nullptr;
	unsigned int* capacity_fault_device = nullptr;
	bool replay_training = false;
	std::deque<TrainingSlot> training_slots;

	void forgetZeroedCounters()
	{
		for (auto& tracker : by_views) tracker.zeroed_counter = nullptr;
	}
};
extern PairReplayState g_pair_replay;

inline PairCountTracker& pairTracker(int views)
{
	return g_pair_replay.by_views[views-1];
}

void throwIfOverflowed(int64_t upto, cudaStream_t stream);
}

namespace CudaRasterizer
{
	struct TileSplitRoute
	{
		int max_workers;
		double pairs_per_tile_split;
		uint32_t tile_split_min;
		double depth_factor;
		double depth_cap_multiplier;
		double bucket_wave_warps;
		int sms;
	};

	const TileSplitRoute& selectTrainingRoute(int device, bool multi_view);
	const TileSplitRoute& selectRenderRoute(int device);
	void resetTileSplitPolicy();
}
