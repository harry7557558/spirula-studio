#include "NativeBuffer.h"
// Modified for Spirula Studio: native CUDA storage and execution.
#include <cuda_runtime_api.h>
#include <cstdint>
#include <initializer_list>
#include <vector>
#include "common/overflow.h"
#include "rasterizer/rasterizer.h"
#include "training/execution.h"

namespace
{
constexpr int kBackwardRecordsMax = 5;
}

void launchPendingIteration(Execution& execution)
{
	if (execution.pending.B != 0)
		launchIteration(execution);
}

void launchIteration(Execution& execution)
{
	PendingIteration& pending = execution.pending;
	pending.B = 0;
	const cudaError_t e = execution.graph.launch(execution.list, cudaStreamDefaultPtr());
	pending.keep.clear();
	SS_IGS_CUDA(e);
}

void launchRemainingLoss(Execution& execution)
{
	if (execution.list.empty())
		return;
	const cudaError_t e = execution.list.launchDirect(cudaStreamDefaultPtr());
	execution.pending.keep.clear();
	SS_IGS_CUDA(e);
}

void dropPendingIteration(Execution& execution)
{
	if (execution.list.count > 0)
		CudaRasterizer::invalidateSortLookbackReuse();
	execution.list.count = 0;
	execution.pending.B = 0;
	execution.pending.keep.clear();
}

void joinAfter(launch_graph::List& list, int first)
{
	unsigned int predecessor_mask = 0u;
	for (int j = 0; j < first; ++j)
	{
		const unsigned int d = list.recs[j].deps;
		predecessor_mask |= d == launch_graph::kAfterPrevious ? (j > 0 ? launch_graph::recordBit(j - 1) : 0u) : d;
	}
	const unsigned int sink_mask = (launch_graph::recordBit(first) - 1u) & ~predecessor_mask;
	for (int k = first; k < list.count; ++k)
	{
		launch_graph::Record& r = list.recs[k];
		if ((k == first && r.deps == launch_graph::kAfterPrevious) || r.deps == 0u)
			r.deps = sink_mask;
	}
}

void markForwardPending(Execution& execution, int B, std::initializer_list<const igs::Tensor*> owners,
	const std::vector<igs::Tensor>& tile_caches)
{
	PendingIteration& pending = execution.pending;
	pending.B = B;
	pending.keep.clear();
	for (const igs::Tensor* const t : owners)
		pending.keep.push_back(*t);
	pending.keep.insert(pending.keep.end(), tile_caches.begin(), tile_caches.end());
}

bool backwardJoinsPendingForward(Execution& execution, int B)
{
	return execution.pending.B == B && execution.list.count + kBackwardRecordsMax <= launch_graph::kMaxRecords;
}

void launchStatistics(launch_graph::List& stats)
{
	SS_IGS_CUDA(stats.launchDirect(cudaStreamDefaultPtr()));
}

void DrainPairCountsCUDA(Execution& execution)
{
	launchPendingIteration(execution);
	CudaRasterizer::drainPairCounts();
}

namespace
{
void clearReplayLog(Execution& execution)
{
	ReplayLog& log = execution.replay;
	for (TrainingCall& c : log.calls)
		c = TrainingCall{};
	log.open = nullptr;
}

void rebaseEmaIfNeeded(Execution& execution, Optimizer& optimizer)
{
	if (optimizer.needsEmaRebase())
	{
		CheckPairOverflowCUDA(execution, optimizer, PairCountMode::CheckOnly);
		optimizer.rebaseEma();
	}
}
}

TrainingCall& bindTrainingStep(Execution& execution, Optimizer& optimizer, const MainAdamBindArgs& bind)
{
	rebaseEmaIfNeeded(execution, optimizer);
	ReplayLog& log = execution.replay;
	const int64_t sequence = log.next_sequence++;
	TrainingCall& call = log.at(sequence);
	call.sequence = sequence;
	call.bind = bind;
	call.checkpoint = optimizer.bindStep(bind);
	call.stats_records = 0;
	log.open = &call;
	return call;
}

void completeTrainingStep(Execution& execution, Optimizer& optimizer)
{
	launchPendingIteration(execution);
	optimizer.unbindStep();
	execution.replay.open = nullptr;
}

void logTrainingLoss(Execution& execution, TrainingCall& call, const int loss_record,
	const std::vector<igs::Tensor>& targets, const igs::Tensor& packed_gradient,
	const igs::Tensor& raster_gradient)
{
	call.loss.copyFrom(execution.list.recs[loss_record]);
	call.loss_targets = targets;
	call.packed_gradient = packed_gradient;
	call.raster_gradient = raster_gradient;
}

void logTrainingStatistics(TrainingCall& call, const launch_graph::List& stats,
	std::initializer_list<const igs::Tensor*> inputs,
	std::initializer_list<const std::vector<igs::Tensor>*> camera_inputs)
{
	for (int k = 0; k < stats.count; ++k)
		call.stats[k].copyFrom(stats.recs[k]);
	call.stats_records = stats.count;
	call.stats_inputs.clear();
	for (const igs::Tensor* const t : inputs)
		call.stats_inputs.push_back(*t);
	for (const std::vector<igs::Tensor>* const v : camera_inputs)
		call.stats_inputs.insert(call.stats_inputs.end(), v->begin(), v->end());
}

namespace
{
void replayCall(Execution& execution, Optimizer& optimizer, TrainingCall& c)
{
	rebaseEmaIfNeeded(execution, optimizer);
	c.checkpoint = optimizer.bindStep(c.bind);
	auto forward = trainingForward(execution, c, true);
	execution.list.append(c.loss);
	backwardAndApplyAdam(execution, forward.context, forward.projected_grads, c.raster_gradient, optimizer);
	if (c.stats_records > 0)
	{
		launch_graph::List stats;
		for (int k = 0; k < c.stats_records; ++k)
			stats.append(c.stats[k]);
		launchStatistics(stats);
	}
	launchPendingIteration(execution);
	optimizer.unbindStep();
}
}

void replayTrainingCalls(Execution& execution, Optimizer& optimizer, int64_t call)
{
	ReplayLog& log = execution.replay;
	for (;;)
	{
		optimizer.restore(log.at(call).checkpoint);
		dropPendingIteration(execution);
		try
		{
			const auto last_completed = log.next_sequence - 1 - (log.open != nullptr);
			for (int64_t c = call; c <= last_completed; ++c)
				replayCall(execution, optimizer, log.at(c));
			if (auto* open = log.open)
			{
				rebaseEmaIfNeeded(execution, optimizer);
				open->checkpoint = optimizer.bindStep(open->bind);
			}
			break;
		}
		catch (const CudaRasterizer::PairOverflow& again)
		{
			call = again.call;
		}
	}
}

Execution::~Execution()
{
	abortReplay();
}

void Execution::abortReplay() noexcept
{
	if (replay_device < 0)
		return;
	int previous = -1;
	const bool have_device = cudaGetDevice(&previous) == cudaSuccess && cudaSetDevice(replay_device) == cudaSuccess;
	if (have_device)
		cudaDeviceSynchronize();
	CudaRasterizer::abortPairOverflowReplay();
	if (have_device)
		pair_overflow::bindAllTranslationUnits(nullptr, nullptr);
	graph.clear();
	dropPendingIteration(*this);
	clearReplayLog(*this);
	if (have_device && previous != replay_device)
		cudaSetDevice(previous);
	replay_device = -1;
}

void SetPairOverflowReplayEnabledCUDA(Execution& execution, const bool on)
{
	ReplayLog& log = execution.replay;
	const unsigned int* const word = CudaRasterizer::setPairOverflowReplayEnabled(on,
		cudaStreamDefaultPtr());
	if (on)
		execution.replay_device = igs::deviceIndex();
	SS_IGS_CUDA(pair_overflow::bindAllTranslationUnits(word, CudaRasterizer::trainingCapacityFaultWord()));
	clearReplayLog(execution);
	log.next_sequence = 0;
	if (!on)
		execution.replay_device = -1;
}

void CheckPairOverflowCUDA(Execution& execution, Optimizer& optimizer, const PairCountMode counts)
{
	for (;;)
	{
		launchPendingIteration(execution);
		if (counts == PairCountMode::CheckOnly && !CudaRasterizer::trainingOverflowed())
			break;
		const int64_t call = CudaRasterizer::checkPairOverflow();
		if (call < 0)
			break;
		CudaRasterizer::clearPairOverflow(cudaStreamDefaultPtr());
		replayTrainingCalls(execution, optimizer, call);
	}
	clearReplayLog(execution);
}
