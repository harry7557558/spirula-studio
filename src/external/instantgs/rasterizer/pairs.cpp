// Modified for Spirula Studio. See README.md for the integration and upstream revision.
#include "rasterizer/pairs.h"

#include "common/overflow.h"
#include "rasterizer/kernels.h"

#include <atomic>
#include <limits>
#include <map>
#include <mutex>

using pair_capacity::g_pair_replay;
using pair_capacity::TrainingSlot;

pair_capacity::PairReplayState pair_capacity::g_pair_replay;

namespace
{

void checkTrainingCapacityFault()
{
	if (g_pair_replay.capacity_fault_host == nullptr)
		return;
	const unsigned int code = *reinterpret_cast<volatile unsigned int*>(g_pair_replay.capacity_fault_host);
	if (code != pair_overflow::kNoCapacityFault)
		throw std::runtime_error("InstantGS training capacity fault " + std::to_string(code));
}

int64_t detectTrainingOverflow(int64_t upto)
{
	checkTrainingCapacityFault();
	while (!g_pair_replay.training_slots.empty() && g_pair_replay.training_slots.front().call <= upto)
	{
		const TrainingSlot s = g_pair_replay.training_slots.front();
		g_pair_replay.training_slots.pop_front();
		if (!s.tracker.consumeTraining(s.idx, false))
			continue;
		for (const TrainingSlot& later : g_pair_replay.training_slots)
			later.tracker.consumeTraining(later.idx, true);
		g_pair_replay.training_slots.clear();
		return s.call;
	}
	return -1;
}

}

void pair_capacity::throwIfOverflowed(int64_t upto, cudaStream_t stream)
{
	const int64_t c = detectTrainingOverflow(upto);
	if (c >= 0)
	{
		CudaRasterizer::clearPairOverflow(stream);
		throw CudaRasterizer::PairOverflow{c};
	}
}

void CudaRasterizer::drainPairCounts()
{
	for (auto& tracker : g_pair_replay.by_views) tracker.drain();
}

void CudaRasterizer::invalidateBinningCounterReuse()
{
	g_pair_replay.forgetZeroedCounters();
	invalidateSortLookbackReuse();
}

static void resetPairReplay(bool enabled)
{
	g_pair_replay.replay_training = enabled;
	g_pair_replay.training_slots.clear();
}

void CudaRasterizer::abortPairOverflowReplay() noexcept
{
	resetPairReplay(false);
	for (auto& tracker : g_pair_replay.by_views) tracker.discardPending();
	g_pair_replay.forgetZeroedCounters();
	if (g_pair_replay.capacity_fault_host)
		*g_pair_replay.capacity_fault_host = 0u;
}

static void initializePairTrackers()
{
	for (auto& tracker : g_pair_replay.by_views) tracker.init();
}

void CudaRasterizer::clearPairOverflow(cudaStream_t stream)
{
	requireCuda(cudaMemsetAsync(g_pair_replay.overflow_flag, 0, sizeof(unsigned int), stream),
		"pair overflow flag clear");
}

unsigned int* CudaRasterizer::setPairOverflowReplayEnabled(bool on, cudaStream_t stream)
{
	unsigned int stale = 0u;
	if (on && g_pair_replay.overflow_flag == nullptr)
	{
		void* d = nullptr;
		requireCuda(cudaMalloc(&d, sizeof(unsigned int)), "pair overflow flag allocation");
		std::unique_ptr<void, decltype(&cudaFree)> flag(d, &cudaFree);
		void* h = nullptr;
		requireCuda(cudaHostAlloc(&h, sizeof(unsigned int), cudaHostAllocMapped), "capacity fault word allocation");
		std::unique_ptr<void, decltype(&cudaFreeHost)> fault(h, &cudaFreeHost);
		void* alias = nullptr;
		requireCuda(cudaHostGetDevicePointer(&alias, h, 0), "capacity fault word mapping");
		*static_cast<unsigned int*>(h) = 0u;
		requireCuda(cudaMemsetAsync(d, 0, sizeof(unsigned int), stream), "pair overflow flag clear");
		g_pair_replay.capacity_fault_device = static_cast<unsigned int*>(alias);
		g_pair_replay.capacity_fault_host = static_cast<unsigned int*>(fault.release());
		g_pair_replay.overflow_flag = static_cast<unsigned int*>(flag.release());
	}
	else if (g_pair_replay.overflow_flag != nullptr)
	{
		if (!on && g_pair_replay.replay_training)
			requireCuda(cudaMemcpy(&stale, g_pair_replay.overflow_flag, sizeof(stale), cudaMemcpyDeviceToHost),
				"pair overflow flag read");
		requireCuda(cudaMemsetAsync(g_pair_replay.overflow_flag, 0, sizeof(unsigned int), stream),
			"pair overflow flag clear");
	}
	if (!on && g_pair_replay.replay_training)
		checkTrainingCapacityFault();
	resetPairReplay(on);
	if (stale != 0u)
		throw std::runtime_error("pair overflow flag must be 0 after training, got " + std::to_string(stale));
	return on ? g_pair_replay.overflow_flag : nullptr;
}

unsigned int* CudaRasterizer::trainingCapacityFaultWord()
{
	return g_pair_replay.replay_training ? g_pair_replay.capacity_fault_device : nullptr;
}

int64_t CudaRasterizer::checkPairOverflow()
{
	return g_pair_replay.replay_training ? detectTrainingOverflow(std::numeric_limits<int64_t>::max()) : -1;
}

bool CudaRasterizer::trainingOverflowed()
{
	checkTrainingCapacityFault();
	for (const TrainingSlot& s : g_pair_replay.training_slots)
		if (s.tracker.peekTraining(s.idx))
			return true;
	return false;
}

namespace CudaRasterizer
{
namespace
{
struct TileSplitPolicy
{
	TileSplitRoute route[2];
	TileSplitRoute render;
};

struct DeviceTileSplitPolicy : TileSplitPolicy
{
	int device = -1;
	unsigned int generation = 0;
};
inline thread_local DeviceTileSplitPolicy tile_split_policy;

constexpr double kTileSplitPairsCoefficient = 16.0;
constexpr uint32_t kTileSplitMin = 128;
constexpr double kTileSplitDepthFactor = 2.0;
static_assert(kTileSplitMin >= (BLOCK_X * BLOCK_Y) && kTileSplitMin % (BLOCK_X * BLOCK_Y) == 0,
	"a split part is whole blocks");

struct TileSplitPolicyRequest
{
	std::vector<BackwardVariant> render_backward_variants;
	bool render = true;
	bool prepared = false;
};

inline int routeBucketWarps(int device, const std::vector<BackwardVariant>& variants, int b)
{
	int warps = 0;
	for (const auto& [B, abs_grad, cov2D] : variants)
		if ((B > 1) == (b == 1))
		{
			const int w = BACKWARD::bucketActiveWarps(device, (int)B, renderVariant(abs_grad, cov2D));
			warps = warps == 0 ? w : std::min(warps, w);
		}
	return warps;
}

inline TileSplitPolicy derivePolicy(int device, const TileSplitPolicyRequest& request)
{
	const int sms = multiprocessorCount(device);
	const auto route = [&](const int resident_blocks, const int bucket_warps) {
		const int workers = (int)std::max<long long>(1, (long long)resident_blocks * sms);
		return TileSplitRoute{workers, kTileSplitPairsCoefficient * sms, kTileSplitMin, kTileSplitDepthFactor,
			1.0 + 1.0 / kTileSplitDepthFactor, (double)((long long)bucket_warps * sms), sms};
	};
	TileSplitPolicy policy = {};
	for (int b = 0; b < 2; ++b)
	{
		const int warps = routeBucketWarps(device, request.render_backward_variants, b);
		if (warps > 0)
			policy.route[b] = route(FORWARD::trainingResidentBlocks(b + 1), warps);
	}
	if (request.render)
	{
		const TileSplitRoute& single = policy.route[0];
		if (single.max_workers > 0)
			policy.render = single;
		else
		{
			const int warps = routeBucketWarps(device, {{1, false, false}, {1, true, false}, {1, true, true}}, 0);
			policy.render = route(FORWARD::trainingResidentBlocks(1), warps);
		}
	}
	return policy;
}

inline std::mutex g_policy_mutex;
inline TileSplitPolicyRequest g_policy_request;
inline std::atomic<unsigned int> g_policy_generation = 1;
inline std::map<int, TileSplitPolicy> g_policies;

}

void resetTileSplitPolicy()
{
	const std::lock_guard<std::mutex> lock(g_policy_mutex);
	g_policy_request = {};
	g_policies.clear();
	g_policy_generation.fetch_add(1, std::memory_order_relaxed);
}

static TileSplitPolicy devicePolicy(int device, unsigned int& generation)
{
	const std::lock_guard<std::mutex> lock(g_policy_mutex);
	auto found = g_policies.find(device);
	if (found == g_policies.end())
		found = g_policies.emplace(device, derivePolicy(device, g_policy_request)).first;
	generation = g_policy_generation.load(std::memory_order_relaxed);
	return found->second;
}

static void prepareTileSplitPolicy(int device, const std::vector<BackwardVariant>& render_backward_variants,
	bool render)
{
	{
		const std::lock_guard<std::mutex> lock(g_policy_mutex);
		TileSplitPolicyRequest& request = g_policy_request;
		if (!request.prepared)
			request = {{}, false, true};
		for (const auto& variant : render_backward_variants)
			if (std::find(request.render_backward_variants.begin(), request.render_backward_variants.end(), variant)
				== request.render_backward_variants.end())
				request.render_backward_variants.push_back(variant);
		request.render = request.render || render;
		g_policies.clear();
		g_policy_generation.fetch_add(1, std::memory_order_relaxed);
	}
	unsigned int generation = 0;
	devicePolicy(device, generation);
	initializePairTrackers();
}

static const TileSplitPolicy& selectTileSplitPolicy(int device)
{
	if (tile_split_policy.device == device
		&& tile_split_policy.generation == g_policy_generation.load(std::memory_order_relaxed))
		return tile_split_policy;
	static_cast<TileSplitPolicy&>(tile_split_policy) = devicePolicy(device, tile_split_policy.generation);
	tile_split_policy.device = device;
	return tile_split_policy;
}

const TileSplitRoute& selectRenderRoute(int device)
{
	const auto& policy = selectTileSplitPolicy(device);
	if (policy.render.max_workers > 0)
		return policy.render;
	prepareTileSplitPolicy(device, {}, true);
	return selectTileSplitPolicy(device).render;
}

const TileSplitRoute& selectTrainingRoute(int device, bool multi_view)
{
	const auto& route = selectTileSplitPolicy(device).route[multi_view];
	if (route.max_workers <= 0)
		throw std::runtime_error(std::string("tile split route of a ") + (multi_view ? "multi" : "single")
			+ "-view training draw must be prepared, got none");
	return route;
}

void prepareTrainingRoutes(int device, const std::vector<BackwardVariant>& variants)
{
	prepareTileSplitPolicy(device, variants, false);
}
}
