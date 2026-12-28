#include "rasterizer/buffers.h"
#include "common/launch_graph.h"
#include "rasterizer/pairs.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <limits>
#include <map>
#include <mutex>
#include <stdexcept>

using pair_capacity::PairCountTracker;
using pair_capacity::ReadbackSlot;
using pair_capacity::g_pair_replay;
using pair_capacity::pairTracker;
using pair_capacity::throwIfOverflowed;

static int getHigherMsb(unsigned int n)
{
	return n == 0u ? 0 : 32 - __builtin_clz(n);
}

static ImageTileSplitRule imageTileSplitRule(const unsigned int* d_count, unsigned int cap, int num_tiles,
	const CudaRasterizer::TileSplitRoute& policy)
{
	const double ppp = policy.pairs_per_tile_split;
	const auto bound = [](double pairs) {
		return pairs <= 0.0 ? 0u : (uint32_t)std::min(std::ceil(pairs), (double)std::numeric_limits<uint32_t>::max());
	};
	return {d_count, cap, policy.tile_split_min, (uint32_t)std::max(1.0, std::round(ppp)), policy.depth_factor,
		bound(32.0 * (kLightBucketWaves * policy.bucket_wave_warps - (double)num_tiles)),
		bound(32.0 * (kHeavyBucketWaves * policy.bucket_wave_warps - (double)num_tiles))};
}

struct TileSplitBound
{
	uint32_t cap;
	int workers;
};

static TileSplitBound tileSplitBound(size_t sort_capacity, const ImageTileSplitRule& rule,
	const CudaRasterizer::TileSplitRoute& policy)
{
	const double by_list = policy.depth_cap_multiplier * (double)sort_capacity / (double)policy.tile_split_min;
	const double by_rule = policy.depth_cap_multiplier * (double)rule.pairs_per_tile_split
		* (1.0 + 1.0 / (double)policy.tile_split_min) + 1.0;
	const uint32_t cap = (uint32_t)std::min(by_list, by_rule) + 1u;
	return {cap, (int)std::min<uint32_t>(cap, (uint32_t)policy.max_workers)};
}

static launch_graph::Graph& renderForwardGraph()
{
	static launch_graph::Graph graph;
	return graph;
}

void CudaRasterizer::resetRasterizerState()
{
	for (auto& tracker : g_pair_replay.by_views) tracker.resetScene();
	invalidateSortLookbackReuse();
	resetTileSplitPolicy();
	renderForwardGraph().clear();
}

struct ForwardChain : launch_graph::List
{
	ForwardChain(bool graph, cudaStream_t stream) : graph(graph), stream(stream) {}
	const bool graph;
	const cudaStream_t stream;
	void flush()
	{
		if (!graph)
			requireCuda(launchDirect(stream), "forward launch");
	}
};

struct ForwardRecords
{
	FORWARD::PreprocessRecords projection;
	int prologue = -1, sort = -1, ranges = -1, buckets = -1, readback = -1;
	int schedule = 0, schedule_end = 0;
	int work_order = -1, render = -1;
	bool render_can_overlap_tile_order = false;
};

static void wireForward(launch_graph::List& list, const ForwardRecords& at)
{
	using launch_graph::kAfterPrevious;
	using launch_graph::recordBit;
	list.setDependencies(at.prologue, recordBit(at.projection.preprocess));
	if (at.sort >= 0)
		list.setDependencies(at.sort, recordBit(at.projection.walk) | recordBit(at.prologue));
	const unsigned int bucket_bit = recordBit(at.buckets);
	unsigned int render_deps = at.readback >= 0 ? bucket_bit : kAfterPrevious;
	if (at.schedule_end > at.schedule)
	{
		list.setDependencies(at.schedule, recordBit(at.ranges));
		render_deps = bucket_bit | (!at.render_can_overlap_tile_order ? recordBit(at.schedule_end - 1) : 0u);
	}
	if (at.work_order >= 0)
	{
		if (render_deps == kAfterPrevious)
			render_deps = recordBit(at.work_order - 1);
		list.setDependencies(at.work_order, bucket_bit);
	}
	if (render_deps != kAfterPrevious)
		list.setDependencies(at.render, render_deps);
}

static CudaRasterizer::BinningState prepareBinningState(
	const CudaRasterizer::Rasterizer::ResizeBuffer& binningBuffer, const PairCountTracker& pairs, unsigned int cap,
	size_t splats, cudaStream_t stream)
{
	using namespace CudaRasterizer;
	std::uintptr_t size = 0;
	BinningState::fromChunk(size, (size_t)cap, splats);
	auto chunkptr = reinterpret_cast<std::uintptr_t>(binningBuffer(size + kChunkAlign));
	BinningState binningState = BinningState::fromChunk(chunkptr, (size_t)cap, splats);
	if (pairs.zeroed_counter != binningState.emit_counter)
		cudaMemsetAsync(binningState.emit_counter, 0, FORWARD::kEmitCounterWords * sizeof(unsigned int), stream);
	g_pair_replay.forgetZeroedCounters();
	return binningState;
}

// The pair sentinel also publishes the packed row count. Cold draws use the exact scan slot.
unsigned CudaRasterizer::visibleProjections(int views, int slot)
{
	auto& pairs = pairTracker(views);
	constexpr int N = PairCountTracker::kSlots;
	return reinterpret_cast<volatile unsigned*>(pairs.pinned)[2*N + (slot < 0 ? N : slot%N)];
}

static int exactPairCount(const CudaRasterizer::Rasterizer::ResizeBuffer& binningBuffer,
	const CudaRasterizer::GeometryState& geomState, int Pflat, int total_tiles, int64_t training_call,
	PairCountTracker& pairs, CudaRasterizer::BinningState& binningState, cudaStream_t stream, const unsigned* projected)
{
	using namespace CudaRasterizer;
	if (projected)
		requireCuda(cudaMemcpyAsync(pairs.pinned + 3*PairCountTracker::kSlots, projected, sizeof(unsigned),
			cudaMemcpyDeviceToHost,stream), "exact projection count");
	int num_rendered;
	requireCuda(cudaMemcpyAsync(&num_rendered, geomState.point_offsets + Pflat - 1, sizeof(num_rendered),
		cudaMemcpyDeviceToHost, stream), "exact pair count copy");
	requireCuda(cudaStreamSynchronize(stream), "exact pair count synchronization");
	if (training_call >= 0)
		throwIfOverflowed(training_call - 1, stream);
	if ((unsigned int)num_rendered > radix_sort::kMaxItems)
		throw std::runtime_error("exact pair count must be at most " + std::to_string(radix_sort::kMaxItems) + ", got "
			+ std::to_string((unsigned int)num_rendered));
	if (num_rendered > 0)
		pairs.learnExactCount((unsigned int)num_rendered, Pflat, total_tiles);
	size_t binning_chunk_size = required<BinningState>(num_rendered);
	auto binning_chunkptr = reinterpret_cast<std::uintptr_t>(binningBuffer(binning_chunk_size));
	binningState = BinningState::fromChunk(binning_chunkptr, num_rendered);
	g_pair_replay.forgetZeroedCounters();
	return num_rendered;
}

static int packBucketWord(unsigned int bucket_cap, int bucket_shift)
{
	return (int)((bucket_cap << FORWARD::kBucketShiftBits) | (unsigned int)bucket_shift);
}
static unsigned int bucketWordCap(int bucket_word) { return (unsigned int)bucket_word >> FORWARD::kBucketShiftBits; }
static unsigned int bucketCapacity(int sort_capacity, const ImageTileSplitRule& image_rule, int total_tiles)
{
	const long long light_len = std::min<long long>(sort_capacity, (long long)image_rule.light_pairs);
	const long long heavy_len = std::min<long long>(sort_capacity, (long long)image_rule.heavy_pairs);
	const auto buckets = [](long long len, int shift) { return (len + (1ll << shift) - 1) >> shift; };
	return (unsigned int)(std::max({buckets(light_len, kMinBucketShift), buckets(heavy_len, kMidBucketShift),
			buckets((long long)sort_capacity, kMaxBucketShift)})
		+ (long long)total_tiles + 256ll);
}

struct LastSortShape
{
	const void* temp = nullptr;
	unsigned int cap = 0;
	int sort_begin_bit = 0;
	int packed_end_bit = 0;
	bool same(const void* t, unsigned int c, int b, int e) const
	{
		return temp != nullptr && temp == t && cap == c && sort_begin_bit == b && packed_end_bit == e;
	}
};
static LastSortShape g_sort_lookback;

void CudaRasterizer::invalidateSortLookbackReuse()
{
	g_sort_lookback = {};
}

template<int B, bool RENDER>
static FORWARD::TileOrderTable recordTileOrder(ForwardChain& chain, ForwardRecords& at,
	const CudaRasterizer::Rasterizer::TileOrder& order, const CudaRasterizer::ImageState& imgState, int num_tiles,
	int sort_capacity)
{
	at.schedule = at.schedule_end = chain.count;
	FORWARD::TileOrderTable table = {};
	table.cameras = divisor((uint32_t)B);
	table.tiles_per_camera = (uint32_t)num_tiles;
	tile_schedule::Targets<tile_schedule::slotsFor<B>()> targets;
	int slots = 0;
	bool render_can_overlap_tile_order = false;
	if constexpr (RENDER)
	{
		static_assert(B == 1, "render accepts one camera");
		if (sort_capacity <= 0)
			return table;
		targets.order_out[slots++] = imgState.tile_order;
		table.order[0] = imgState.tile_order;
	}
	else
	{
		render_can_overlap_tile_order = true;
		for (int cam = 0; cam < B; ++cam)
		{
			table.order[cam] = order.cache[cam];
			if (order.ready[cam])
				continue;
			render_can_overlap_tile_order = render_can_overlap_tile_order && (B == 1 || order.stale[cam]);
			targets.range_offset[slots] = cam * num_tiles;
			targets.order_out[slots] = order.target[cam];
			++slots;
		}
		if (B == 1 && !order.ready[0] && !order.stale[0])
			table.order[0] = nullptr;
		if (slots == 0)
			return table;
	}
	CudaRasterizer::recordTileSchedule(chain, num_tiles, slots, targets, imgState.ranges);
	at.schedule_end = chain.count;
	at.render_can_overlap_tile_order = render_can_overlap_tile_order;
	chain.flush();
	return table;
}

static void recordPrologue(ForwardChain& chain, ForwardRecords& at, const launch_graph::List* pending,
	const CudaRasterizer::BinningState& binningState, const CudaRasterizer::ImageState& imgState,
	const radix_sort::SortScratch& scratch, const int sort_capacity, const int sort_begin_bit, const int packed_end_bit,
	const int total_tiles)
{
	const bool reuse_lookback = (pending == nullptr || pending->count == 0)
		&& g_sort_lookback.same(binningState.list_sorting_space, (unsigned int)sort_capacity, sort_begin_bit,
			packed_end_bit);
	g_sort_lookback = {};
	radix_sort::ClearPlan sort_clear{};
	if (scratch.num_passes != 0)
	{
		sort_clear = radix_sort::clearPlan(scratch);
		if (reuse_lookback)
			sort_clear.num_passes = 0;
	}
	CudaRasterizer::recordForwardClear(chain, sort_clear, imgState, total_tiles);
	at.prologue = chain.count - 1;
	chain.flush();
}

static int recordBucketsAndReadback(ForwardChain& chain, ForwardRecords& at, PairCountTracker& pairs,
	const CudaRasterizer::BinningState& binningState, const CudaRasterizer::ImageState& imgState,
	const CudaRasterizer::TileSplitState& tileSplitState, const TileSplitBound& tile_split_bound,
	const ImageTileSplitRule& image_rule,
	const unsigned int emit_cap_run, const int Pflat,
	const int total_tiles, const int64_t training_call, ReadbackSlot& readback, const bool offsets, const unsigned* projected)
{
	const int pair_slot = emit_cap_run > 0 ? pairs.claimReadback(binningState.emit_counter, emit_cap_run, Pflat,
		chain.stream, readback, training_call >= 0 ? g_pair_replay.overflow_flag : nullptr) : -1;
	if (training_call >= 0 && pair_slot >= 0)
		g_pair_replay.training_slots.push_back({pairs, pair_slot, training_call});
	BucketStatusTail* const status_tail = bucketStatusTail(imgState.bucket_scan_status, total_tiles);
	const TileSplitPlan tile_split = {
		imgState.tile_split_first, tileSplitState.tile_split_list, &status_tail->tile_split_count,
		tileSplitState.tile_split_local_T_ready, tileSplitState.tile_split_color_ready, tile_split_bound.cap,
		&status_tail->image_plan};
	CudaRasterizer::recordBucketOffsets(chain, total_tiles, imgState, image_rule, tile_split, offsets);
	at.buckets = chain.count - 1;
	if (readback.mapped_count != nullptr)
	{
		readback.projected = projected;
		at.readback = chain.count;
		CudaRasterizer::recordPairReadback(chain, readback);
		// The host can validate capacity as soon as all splats emit. The
		// counter itself remains live until sorting and bucket planning finish.
		if (chain.graph && at.projection.walk >= 0) {
			chain.setDependencies(at.readback, launch_graph::recordBit(at.projection.walk));
			chain.setDependencies(at.readback + 1, launch_graph::recordBit(at.readback) |
				launch_graph::recordBit(at.buckets));
		}
	}
	chain.flush();
	return pair_slot;
}

static void finishForwardChain(ForwardChain& chain, const ForwardRecords& at, launch_graph::List* pending)
{
	if (chain.graph)
	{
		wireForward(chain, at);
		if (pending != nullptr)
			pending->copyFrom(chain);
		else
			requireCuda(renderForwardGraph().launch(chain, chain.stream), "forward graph launch");
	}
}

template<int B, FORWARD::Variant VARIANT>
static CudaRasterizer::Rasterizer::ForwardResult forwardImpl(
	const CudaRasterizer::Rasterizer::ResizeBuffers& buffers, const CudaRasterizer::Rasterizer::Cameras& cams,
	const CudaRasterizer::Rasterizer::GaussianInputs& scene, const CudaRasterizer::Rasterizer::ImageSettings& image,
	void* out_color, float* cov2D_depth, const CudaRasterizer::Rasterizer::TileOrder& order,
	const int64_t training_sequence, const CudaRasterizer::TileSplitRoute& capacity, cudaStream_t stream,
	launch_graph::List* pending)
{
	using namespace CudaRasterizer;
	static_assert(B >= 1 && B <= kMaxBatchViews, "one camera or a flat batch of up to kMaxBatchViews");
	constexpr bool RENDER = !FORWARD::storesTraining(VARIANT);
	PairCountTracker& pairs = pairTracker(B);
	const int Pflat = B * scene.P;

	const auto tile_columns = horizontalTiles(int64_t{image.width});
	const auto tile_rows = verticalTiles(int64_t{image.height});
	const int64_t tiles_per_camera = tile_columns * tile_rows;
	constexpr int64_t kTileLimit = int64_t{1} << (kPairKeyDepthBudget - kTieDepthBits);
	if (tile_columns <= 0 || tile_rows <= 0 || B * tiles_per_camera >= kTileLimit)
		throw std::runtime_error("image tiles of a draw must be in [1, " + std::to_string(kTileLimit) + "), got "
			+ std::to_string(B * tiles_per_camera));
	const dim3 tile_grid((unsigned int)tile_columns, (unsigned int)tile_rows, 1);
	const int num_tiles = (int)tiles_per_camera;
	const int total_tiles = B * num_tiles;

	std::uintptr_t end = 0;
	GeometryState::fromChunk(end, Pflat, scene.rows);
	size_t chunk_size = end + kChunkAlign;
	auto chunkptr = reinterpret_cast<std::uintptr_t>(buffers.geometry(chunk_size));
	GeometryState geomState = GeometryState::fromChunk(chunkptr, Pflat, scene.rows);

	const size_t contributor_words = CudaRasterizer::contributorWords(B, image.width, image.height);
	size_t img_chunk_size = CudaRasterizer::imageStateBytes(contributor_words, total_tiles, B == 1);
	auto img_chunkptr = reinterpret_cast<std::uintptr_t>(buffers.image(img_chunk_size));
	ImageState imgState = ImageState::fromChunk(img_chunkptr, contributor_words, total_tiles, B == 1);

	if (!RENDER && training_sequence >= 0)
		throwIfOverflowed(training_sequence - 2, stream);
	const unsigned int cap = pairs.planCapacity(Pflat, total_tiles);
	BinningState binningState{};
	ForwardChain chain(cap > 0, stream);
	ForwardRecords at;

	const int packed_begin_bit = getHigherMsb((unsigned int)total_tiles);
	// The packed key holds the tile ID, quantized depth code and full 32-bit Gaussian ID.
	const int packed_end_bit = packedKeyEndBit(packed_begin_bit);
	const int sort_begin_bit = packed_begin_bit + kTieDepthBits;
	const float depth_scale = cams.depth_scale;

	const auto project = [&](uint32_t* counts, uint64_t* keys, unsigned int* counter,
		unsigned int emit_capacity, uint4* large_splats, unsigned int large_splat_capacity) {
		const FORWARD::PreprocessOutput output{
			geomState.means2D_conic_opacity, tile_grid, counts, cov2D_depth, geomState.rgb_opacity,
			RENDER ? nullptr : geomState.visibility_filter_bits, keys, counter, emit_capacity, depth_scale,
			packed_begin_bit, large_splats, large_splat_capacity};
		FORWARD::preprocess(scene, image, cams, RENDER ? nullptr : geomState.clamped_bits, output,
			stream, chain.graph ? &chain : nullptr, at.projection);
	};

	int sort_capacity;
	const unsigned int* sort_count = nullptr;
	unsigned int* emit_counter = nullptr;
	if (cap > 0)
	{
		binningState = prepareBinningState(buffers.binning, pairs, cap, (size_t)Pflat, stream);
		emit_counter = binningState.emit_counter;
		project(nullptr, binningState.point_list_keys_ids_unsorted, emit_counter, cap,
			binningState.large_splat_list, FORWARD::largeSplatCapacity(cap));
		sort_capacity = (int)cap;
		sort_count = emit_counter;
	}
	else
	{
		project(geomState.point_offsets, nullptr, nullptr, 0u, nullptr, 0u);
		scanPairOffsets(geomState, Pflat, stream);
		sort_capacity = exactPairCount(buffers.binning, geomState, Pflat, total_tiles, training_sequence,
			pairs, binningState, stream, scene.rows.counter);
		if (sort_capacity > 0)
		{
			sort_count = geomState.point_offsets + Pflat - 1;
			duplicatePairs(scene, cams, image, geomState, binningState, tile_grid, packed_begin_bit, packed_end_bit,
				stream);
		}
	}

	const auto scratch = sort_count == nullptr ? radix_sort::SortScratch{} : radix_sort::bindScratch(
		binningState.list_sorting_space, (unsigned int)sort_capacity, sort_begin_bit, packed_end_bit);
	recordPrologue(chain, at, pending, binningState, imgState, scratch, sort_capacity, sort_begin_bit, packed_end_bit,
		total_tiles);

	if (sort_count != nullptr)
	{
		at.sort = chain.count;
		radix_sort::record(chain, scratch, binningState.point_list_keys_ids_unsorted,
			binningState.point_list_keys_ids, binningState.point_list_keys_ids_unsorted, (unsigned int)sort_capacity,
			sort_count, sort_begin_bit, packed_end_bit);
		chain.flush();
		recordTileRanges(chain, binningState, imgState, emit_counter, sort_capacity, total_tiles, packed_begin_bit,
			capacity.sms);
		at.ranges = chain.count - 1;
		chain.flush();
	}

	const ImageTileSplitRule image_rule = imageTileSplitRule(emit_counter, (unsigned int)sort_capacity, total_tiles,
		capacity);
	const unsigned int bucket_sum = image.fused ? 0u : bucketCapacity(sort_capacity, image_rule, total_tiles);
	const TileSplitBound tile_split_bound = tileSplitBound(sort_capacity, image_rule, capacity);
	auto sample_chunkptr = reinterpret_cast<std::uintptr_t>(
		buffers.sample((RENDER || image.fused ? 0 : required<SampleState>(bucket_sum))
		+ required<TileSplitState>(tile_split_bound.cap)));
	const SampleState sampleState = RENDER || image.fused ? SampleState{} : SampleState::fromChunk(sample_chunkptr, bucket_sum);
	const TileSplitState tileSplitState = TileSplitState::fromChunk(sample_chunkptr, tile_split_bound.cap);

	ReadbackSlot readback{};
	const int pair_slot = recordBucketsAndReadback(chain, at, pairs, binningState, imgState, tileSplitState,
		tile_split_bound,
		image_rule, cap, Pflat, total_tiles, training_sequence, readback, !RENDER, scene.rows.counter);

	const FORWARD::TileOrderTable tile_order = recordTileOrder<B, RENDER>(chain, at, order, imgState, num_tiles,
		sort_capacity);
	BucketStatusTail* const status_tail = bucketStatusTail(imgState.bucket_scan_status, total_tiles);
	if (!RENDER && !image.fused)
	{
		recordBucketWorkOrder(chain, imgState, sampleState, total_tiles, status_tail, bucket_sum);
		at.work_order = chain.count - 1;
		chain.flush();
	}

	const FORWARD::TileSplit tile_split = {
		imgState.tile_split_first, tileSplitState.tile_split_list, &status_tail->tile_split_count,
			&status_tail->render_work_counter,
		tileSplitState.pixels, tileSplitState.tile_split_local_T_ready, tileSplitState.tile_split_color_ready,
		&status_tail->image_plan, tile_split_bound.workers, tile_split_bound.cap};
	at.render = chain.count;
	if (image.fused)
	{
		recordFusedForward(cams, scene, image, geomState, binningState, imgState, tile_order, chain);
		chain.flush();
	}
	else
	{
		FORWARD::render(dim3((unsigned int)(tile_split.num_workers + total_tiles), 1, 1), dim3(BLOCK_X, BLOCK_Y, 1),
			VARIANT,
			tile_split, imgState.ranges, binningState.point_list, imgState.bucket_offsets, sampleState.bucket_to_tile,
			sampleState.sampled_T_ar, image.width, image.height, ProjectionView{geomState.means2D_conic_opacity,scene.rows}, geomState.rgb_opacity,
			imgState.n_contrib, imgState.max_contrib, image.background, out_color, tile_order,
			stream, chain.graph ? &chain : nullptr);
	}

	finishForwardChain(chain, at, pending);
	if (sort_count != nullptr)
		g_sort_lookback = {binningState.list_sorting_space, (unsigned int)sort_capacity, sort_begin_bit,
			packed_end_bit};

	const int image_bucket_shift = imageTileSplitPlan((uint32_t)sort_capacity, image_rule).bucket_shift;
	return {sort_capacity, packBucketWord(bucket_sum, image_bucket_shift), pair_slot, at.render, at.projection.preprocess};
}

CudaRasterizer::Rasterizer::ForwardResult CudaRasterizer::Rasterizer::forward(
	const ResizeBuffers& buffers, const Cameras& cams, const GaussianInputs& scene, const ImageSettings& image,
	__half* out_color, float* cov2D_depth, const TileOrder& order, const int64_t training_sequence,
	int device, cudaStream_t stream, launch_graph::List& pending)
{
	const auto& route = selectTrainingRoute(device, cams.B > 1);
	ForwardResult result;
	dispatchBatch<1>(cams.B, [&](auto b) {
			constexpr auto variant = decltype(b)::value == 1
				? FORWARD::Variant::kTraining : FORWARD::Variant::kTrainingBatch;
			result = forwardImpl<decltype(b)::value, variant>(buffers, cams, scene, image,
				out_color, cov2D_depth, order, training_sequence, route, stream, &pending);
		});
	return result;
}

static BACKWARD::BucketQueue bucketQueue(const CudaRasterizer::ImageState& imgState,
	const CudaRasterizer::SampleState& sampleState, int total_tiles, unsigned int bucket_cap)
{
	BucketStatusTail* const status_tail = bucketStatusTail(imgState.bucket_scan_status, total_tiles);
	return {
		imgState.bucket_offsets + total_tiles - 1, sampleState.work_order, &status_tail->order_base,
		&status_tail->image_plan, &status_tail->backward_work_counter, bucket_cap};
}

namespace
{
constexpr int kBucketShifts = kMaxBucketShift - kMinBucketShift + 1;
constexpr int kRenderVariants = 2 * kRenderVariantsWithoutBackground;

struct BucketOccupancy
{
	int sms = 0;
	std::atomic<bool> background{false};
	std::mutex mutex;
	std::atomic<int> resident[2][kRenderVariants][kBucketShifts]{};
};

BucketOccupancy& bucketOccupancy(int device)
{
	static std::mutex mutex;
	static std::map<int, BucketOccupancy> devices;
	static thread_local int cached_device = -1;
	static thread_local BucketOccupancy* cached = nullptr;
	if (cached_device != device)
	{
		const std::lock_guard<std::mutex> lock(mutex);
		cached = &devices[device];
		cached_device = device;
	}
	return *cached;
}

int bucketResidentBlocks(BucketOccupancy& occupancy, int device, int B, RenderVariant variant, int shift)
{
	auto& slot = occupancy.resident[B > 1][(int)variant][shift - kMinBucketShift];
	int blocks = slot.load(std::memory_order_acquire);
	if (blocks != 0)
		return blocks;
	const std::lock_guard<std::mutex> lock(occupancy.mutex);
	blocks = slot.load(std::memory_order_acquire);
	if (blocks != 0)
		return blocks;
	if (occupancy.sms == 0)
		occupancy.sms = multiprocessorCount(device);
	int per_sm = 0;
	requireCuda(BACKWARD::queryBucketOccupancy(B, variant, shift, per_sm), "render backward occupancy query");
	blocks = occupancy.sms * requireResidentBlocks(per_sm, "render backward");
	slot.store(blocks, std::memory_order_release);
	return blocks;
}

RenderVariant launchedVariant(const BucketOccupancy& occupancy, RenderVariant variant)
{
	return occupancy.background.load(std::memory_order_relaxed) ? withBackground(variant) : variant;
}
}

void CudaRasterizer::setRenderBackground(int device, const float red, const float green, const float blue)
{
	static_assert(NUM_CHANNELS == 3, "one background value per colour channel");
	const float rgb[NUM_CHANNELS] = {red, green, blue};
	uint32_t words[NUM_CHANNELS];
	bool background = false;
	for (int ch = 0; ch < NUM_CHANNELS; ++ch)
	{
		const uint32_t bits = static_cast<__half_raw>(__float2half_rn(rgb[ch])).x;
		words[ch] = bits | (bits << 16);
		background = background || rgb[ch] != 0.0f;
	}
	auto& occupancy = bucketOccupancy(device);
	const std::lock_guard<std::mutex> lock(occupancy.mutex);
	if (background)
		requireCuda(BACKWARD::uploadRenderBackground(words), "render backward background upload");
	occupancy.background.store(background, std::memory_order_relaxed);
}

RenderVariant BACKWARD::launchedRenderVariant(int device, RenderVariant requested)
{
	return launchedVariant(bucketOccupancy(device), requested);
}

int BACKWARD::bucketActiveWarps(int device, int B, RenderVariant requested)
{
	auto& occupancy = bucketOccupancy(device);
	const RenderVariant variant = launchedVariant(occupancy, requested);
	int resident = std::numeric_limits<int>::max();
	for (int shift = kMinBucketShift; shift <= kMaxBucketShift; ++shift)
		resident = std::min(resident, bucketResidentBlocks(occupancy, device, B, variant, shift));
	return (resident / occupancy.sms) * kBucketWarpsPerBlock;
}

void CudaRasterizer::Rasterizer::backward(const Cameras& cams, const GaussianInputs& scene, const ImageSettings& image,
	int sort_capacity, int bucket_word, const unsigned int* visibility_filter_bits, StateBuffers<char*> buffers,
	const __half2* out_color, const uint32_t* dL_dpixels_px2, float* dL_dmean2D_conic_color, float* dL_dmean2D_abs,
	float* dL_dopacity, float* cov2D_depth, const int pair_slot,
	const ShAdamState& sh, const AdamStep& step, uint32_t freq_transmittance_gate, int device, cudaStream_t stream,
	launch_graph::List* record)
{
	using namespace CudaRasterizer;
	const int B = cams.B;
	const int Pflat = B * scene.P;
	auto geom_cursor = reinterpret_cast<std::uintptr_t>(buffers.geometry);
	auto binning_cursor = reinterpret_cast<std::uintptr_t>(buffers.binning);
	auto image_cursor = reinterpret_cast<std::uintptr_t>(buffers.image);
	auto sample_cursor = reinterpret_cast<std::uintptr_t>(buffers.sample);
	GeometryState geomState = GeometryState::fromChunk(geom_cursor, Pflat, scene.rows);
	BinningState binningState = BinningState::fromChunk(binning_cursor, sort_capacity);
	const int total_tiles = B * horizontalTiles(image.width) * verticalTiles(image.height);
	ImageState imgState = ImageState::fromChunk(
		image_cursor, CudaRasterizer::contributorWords(B, image.width, image.height), total_tiles, B == 1);
	const unsigned int bucket_cap = bucketWordCap(bucket_word);
	if (pair_slot >= 0)
		pairTracker(B).markDue(pair_slot);
	if (image.fused)
	{
		if (!record) throw std::logic_error("fused training needs a launch list");
		recordFusedBackward(cams, scene, image, geomState, binningState, imgState, dL_dpixels_px2,
			dL_dmean2D_conic_color, dL_dmean2D_abs, dL_dopacity, cov2D_depth, freq_transmittance_gate, *record);
	}
	else if (bucket_cap != 0)
	{
		const int max_shift = FORWARD::bucketWordShift(bucket_word);
		const SampleState sampleState = SampleState::fromChunk(sample_cursor, (size_t)bucket_cap);
		const BACKWARD::BucketQueue buckets = bucketQueue(imgState, sampleState, total_tiles, bucket_cap);
		auto& occupancy = bucketOccupancy(device);
		const auto requested = renderVariant(dL_dmean2D_abs != nullptr, cov2D_depth != nullptr);
		const RenderVariant variant = launchedVariant(occupancy, requested);
		const int resident = bucketResidentBlocks(occupancy, device, B, variant, max_shift);
		BACKWARD::render(B, imgState.ranges, binningState.point_list,
			image.width, image.height, buckets, max_shift, B == 1 ? 0 : scene.P, imgState.bucket_offsets,
			sampleState.bucket_to_tile, sampleState.sampled_T_ar, ProjectionView{geomState.means2D_conic_opacity,scene.rows}, geomState.rgb_opacity,
			imgState.n_contrib, imgState.max_contrib, out_color, dL_dpixels_px2,
			(Mean2DConicColorGrad*)dL_dmean2D_conic_color, (float2*)dL_dmean2D_abs, dL_dopacity, cov2D_depth,
			variant, resident, freq_transmittance_gate, image.detail, stream, record);
	}

	BACKWARD::preprocessAndStep(B, scene.P, scene.D, (float3*)scene.means3D, visibility_filter_bits,
		(const vec3*)scene.scales, (const vec4*)scene.rotations, image.width, image.height, cams.tan_fovx,
		cams.tan_fovy, cams.fisheye, cams.viewmatrix, scene.sh_rest, geomState.clamped_bits, (const vec3*)cams.campos,
		(const Mean2DConicColorGrad*)dL_dmean2D_conic_color, (const float2*)dL_dmean2D_abs, dL_dopacity,
		cams.image_indices,
		sh, step, stream, record);
}

template <FORWARD::Variant VARIANT>
static int renderDraw(
	const CudaRasterizer::Rasterizer::ResizeBuffers& buffers, const CudaRasterizer::Rasterizer::Cameras& cams,
	const CudaRasterizer::Rasterizer::GaussianInputs& scene, const CudaRasterizer::Rasterizer::ImageSettings& image,
	void* out_color, const CudaRasterizer::TileSplitRoute& route, cudaStream_t stream)
{
	return forwardImpl<1, VARIANT>(buffers, cams, scene, image, out_color,
		nullptr, CudaRasterizer::Rasterizer::TileOrder{}, -1,
		route, stream, nullptr).pair_slot;
}

template <FORWARD::Variant VARIANT>
void CudaRasterizer::Rasterizer::forwardRender(const ResizeBuffers& buffers, const Cameras& cams,
	const GaussianInputs& scene, const ImageSettings& image, void* out_color, int device,
	cudaStream_t stream)
{
	const auto& route = selectRenderRoute(device);
	const auto drawOverflowed = [&]() {
		const int slot = renderDraw<VARIANT>(buffers, cams, scene, image, out_color, route, stream);
		return renderOverflowed(slot);
	};
	if (drawOverflowed())
		drawOverflowed();
}

int CudaRasterizer::Rasterizer::forwardRenderDeferred(const ResizeBuffers& buffers, const Cameras& cams,
	const GaussianInputs& scene, const ImageSettings& image, void* out_color, int device, cudaStream_t stream)
{
	return renderDraw<FORWARD::Variant::kRender>(buffers, cams, scene, image, out_color, selectRenderRoute(device), stream);
}

bool CudaRasterizer::Rasterizer::renderOverflowed(int slot)
{
	return slot >= 0 && pairTracker(1).consumeRender(slot);
}

template void CudaRasterizer::Rasterizer::forwardRender<FORWARD::Variant::kRender>(
	const ResizeBuffers&, const Cameras&, const GaussianInputs&, const ImageSettings&, void*, int,
	cudaStream_t);
template void CudaRasterizer::Rasterizer::forwardRender<FORWARD::Variant::kRenderFP16>(
	const ResizeBuffers&, const Cameras&, const GaussianInputs&, const ImageSettings&, void*, int,
	cudaStream_t);


template <FORWARD::Variant VARIANT>
void CudaRasterizer::Rasterizer::fillBackground(int width, int height, const float* background,
	void* out_color, cudaStream_t stream)
{
	FORWARD::fillBackground<VARIANT>(width, height, background, out_color, stream);
}

template void CudaRasterizer::Rasterizer::fillBackground<FORWARD::Variant::kRender>(
	int, int, const float*, void*, cudaStream_t);
template void CudaRasterizer::Rasterizer::fillBackground<FORWARD::Variant::kRenderFP16>(
	int, int, const float*, void*, cudaStream_t);

void CudaRasterizer::prewarmForward(int views, const LoadScratch& scratch)
{
	FORWARD::loadTrainingKernels(views);
	loadTrainingKernels(views, scratch);
}

void CudaRasterizer::prewarmBackward(int device, int views, bool abs_grad, bool statistics)
{
	BACKWARD::loadTrainingKernels(views, BACKWARD::launchedRenderVariant(device, renderVariant(abs_grad, statistics)));
}
