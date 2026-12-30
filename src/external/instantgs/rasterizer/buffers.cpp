// Modified for Spirula Studio. See README.md for the integration and upstream revision.
#include "rasterizer/buffers.h"

#include <algorithm>

CudaRasterizer::GeometryState CudaRasterizer::GeometryState::fromChunk(std::uintptr_t& cursor, size_t P, ProjectionRows rows)
{
	static thread_local size_t scanned_P = SIZE_MAX, scan_size = 0;
	if (P != scanned_P)
	{
		requireCuda(geometryScanTempBytes(P, scan_size), "geometry scan sizing");
		scanned_P = P;
	}
	GeometryState geom;
	obtain(cursor, geom.clamped_bits, NUM_CHANNELS * (visibilityWords(P) + kMaxBatchViews), kChunkAlign);
	obtain(cursor, geom.point_offsets, P, kChunkAlign);
	geom.scan_size = scan_size;
	obtain(cursor, geom.scanning_space, geom.scan_size, kChunkAlign);
	obtain(cursor, geom.visibility_filter_bits, visibilityWords(P) + kMaxBatchViews, kChunkAlign);
	obtain(cursor, geom.means2D_conic_opacity, rows.size(P), kChunkAlign);
	obtain(cursor, geom.rgb_opacity, rows.size(P), kChunkAlign);
	return geom;
}

CudaRasterizer::GeometryStatisticsView CudaRasterizer::geometryStatisticsView(char* geom_chunk, size_t Pflat)
{
	auto cursor = reinterpret_cast<std::uintptr_t>(geom_chunk);
	const auto geometry = GeometryState::fromChunk(cursor, Pflat);
	return {geometry.means2D_conic_opacity, geometry.visibility_filter_bits};
}

const uint32_t* CudaRasterizer::geometryVisibilityWords(char* geom_chunk, size_t Pflat)
{
	return geometryStatisticsView(geom_chunk, Pflat).visibility_filter_bits;
}

CudaRasterizer::ImageState CudaRasterizer::ImageState::fromChunk(
	std::uintptr_t& cursor, size_t N, size_t num_tiles, bool single_camera)
{
	ImageState img{};
	obtain(cursor, img.n_contrib, 2*N, kChunkAlign);
	obtain(cursor, img.ranges, num_tiles, kChunkAlign);
	obtain(cursor, img.max_contrib, num_tiles, kChunkAlign);
	obtain(cursor, img.bucket_offsets, num_tiles, kChunkAlign);
	obtain(cursor, img.bucket_scan_status, bucketOffsetBlocks((int)num_tiles) + kBucketStatusTail, kChunkAlign);
	obtain(cursor, img.tile_split_first, num_tiles, kChunkAlign);
	if (single_camera)
		obtain(cursor, img.tile_order, num_tiles, kChunkAlign);
	return img;
}

size_t CudaRasterizer::imageStateBytes(size_t N, size_t num_tiles, bool single_camera)
{
	std::uintptr_t size = 0;
	CudaRasterizer::ImageState::fromChunk(size, N, num_tiles, single_camera);
	return size + CudaRasterizer::kChunkAlign;
}

size_t CudaRasterizer::requiredGeometryStateBytes(size_t Pflat)
{
	return required<GeometryState>(Pflat);
}

size_t CudaRasterizer::requiredImageStateBytes(int B, int height, int width)
{
	const size_t num_tiles = (size_t)horizontalTiles(width) * verticalTiles(height);
	return imageStateBytes(contributorWords(B, width, height), B * num_tiles, B == 1);
}

CudaRasterizer::SampleState CudaRasterizer::SampleState::fromChunk(std::uintptr_t& cursor, size_t C)
{
	SampleState sample;
	obtain(cursor, sample.bucket_to_tile, C, kChunkAlign);
	obtain(cursor, sample.work_order, std::min<size_t>(C, kWorkOrderWindow), kChunkAlign);
	obtain(cursor, sample.sampled_T_ar, C * BLOCK_SIZE, kChunkAlign);
	return sample;
}

CudaRasterizer::TileSplitState CudaRasterizer::TileSplitState::fromChunk(std::uintptr_t& cursor, size_t tile_splits)
{
	TileSplitState tile_split;
	obtain(cursor, tile_split.tile_split_list, tile_splits, kChunkAlign);
	obtain(cursor, tile_split.tile_split_local_T_ready, tile_splits, kChunkAlign);
	obtain(cursor, tile_split.tile_split_color_ready, tile_splits, kChunkAlign);
	obtain(cursor, tile_split.pixels.tile_split_local_T, tile_splits * BLOCK_SIZE, kChunkAlign);
	obtain(cursor, tile_split.pixels.tile_split_exit, tile_splits * BLOCK_SIZE, kChunkAlign);
	obtain(cursor, tile_split.pixels.tile_split_last, tile_splits * BLOCK_SIZE, kChunkAlign);
	return tile_split;
}

CudaRasterizer::BinningState CudaRasterizer::BinningState::fromChunk(std::uintptr_t& cursor, size_t P, size_t splats)
{
	BinningState binning;
	obtain(cursor, binning.emit_counter, FORWARD::kEmitCounterWords, kChunkAlign);
	obtain(cursor, binning.point_list_keys_ids_unsorted, P, kChunkAlign);
	obtain(cursor, binning.point_list_keys_ids, P, kChunkAlign);
	binning.point_list = reinterpret_cast<uint32_t*>(binning.point_list_keys_ids_unsorted);
	const size_t sorting_size = radix_sort::tempBytes((unsigned int)P, kPairSortPasses);
	obtain(cursor, binning.list_sorting_space, sorting_size, kChunkAlign);
	obtain(cursor, binning.large_splat_list, FORWARD::largeSplatListItems((unsigned int)P, splats), kChunkAlign);
	return binning;
}
