#pragma once

#include "rasterizer/kernels.h"

namespace CudaRasterizer
{
	constexpr std::size_t kChunkAlign = 128;
	static_assert(kChunkAlign % alignof(uint4) == 0, "chunk regions support vector fills");

	template <typename T>
	static void obtain(std::uintptr_t& cursor, T*& array, std::size_t count, std::size_t alignment)
	{
		cursor = (cursor + alignment - 1) & ~(alignment - 1);
		array = reinterpret_cast<T*>(cursor);
		cursor += count * sizeof(T);
	}

	struct GeometryState
	{
		size_t scan_size;
		char* scanning_space;
		uint32_t* clamped_bits;
		Mean2DConicOpacity* means2D_conic_opacity;
		RGBOpacity* rgb_opacity;
		uint32_t* point_offsets;
		uint32_t* visibility_filter_bits;

		static GeometryState fromChunk(std::uintptr_t& cursor, size_t P, ProjectionRows rows = {});
	};

	struct ImageState
	{
		uint32_t *bucket_offsets;
		unsigned long long* bucket_scan_status;
		uint32_t* max_contrib;

		uint2* ranges;
		uint32_t* n_contrib;

		uint32_t* tile_order;

		uint32_t* tile_split_first;

		static ImageState fromChunk(std::uintptr_t& cursor, size_t N, size_t num_tiles, bool single_camera);
	};

	struct BinningState
	{
		uint64_t* point_list_keys_ids_unsorted;
		uint64_t* point_list_keys_ids;
		uint32_t* point_list;
		char* list_sorting_space;
		uint32_t* emit_counter;
		uint4* large_splat_list;

		static BinningState fromChunk(std::uintptr_t& cursor, size_t P, size_t splats = 0);
	};

	struct SampleState
	{
		uint32_t *bucket_to_tile;
		uint32_t *work_order;
		// Packed T and colour prefix per bucket and tile pixel.
		uint2 *sampled_T_ar;
		static SampleState fromChunk(std::uintptr_t& cursor, size_t C);
	};

	struct TileSplitState
	{
		uint32_t* tile_split_list;
		uint32_t* tile_split_local_T_ready;
		uint32_t* tile_split_color_ready;
		FORWARD::TileSplitPixels pixels;
		static TileSplitState fromChunk(std::uintptr_t& cursor, size_t tile_splits);
	};

	template<typename T>
	size_t required(size_t P)
	{
		std::uintptr_t end = 0;
		T::fromChunk(end, P);
		return end + kChunkAlign;
	}
	size_t imageStateBytes(size_t N, size_t num_tiles, bool single_camera);

	inline size_t contributorWords(int B, int width, int height)
	{
		return (size_t)B * width * (2 * pixel2Rows((size_t)height));
	}

	constexpr int kPairSortPasses = radix_sort::passes(kTieDepthBits, kPairKeyDepthBudget);
	static_assert(kPairSortPasses % 2 == 1, "the pair sort reuses the input buffer as spare");
}
