// Modified for Spirula Studio: native CUDA storage and execution.
#pragma once
#include "NativeBuffer.h"
#include <array>
#include <cstdint>
#include <memory>
#include <vector>
#include "training/adam.h"

using AdamGroupTensors = std::array<igs::Tensor, ADAM::kGroups>;

struct AdamStepRates {
	std::array<float, ADAM::kGroups> step_sizes{};
	float mean_lr = 0.f, rotation_lr = 0.f, opacity_lr = 0.0f, scale_lr = 0.0f, sh_step = 0.0f, inv_bias_correction2_sqrt = 0.0f;
};

struct MainAdamBindArgs
{
	bool sparse = false;
	int64_t step = 0;
	double entropy_weight = 0.0;
	igs::Tensor densification_stats;
	float scale_reg = 0.0f;
	AdamStepRates rates;
};

namespace instantgs {

struct MainAdamTensors {
	AdamGroupTensors parameters, moments, exponents;
};

struct MainAdamSteps {
	double beta1 = 0, beta2 = 0, eps = 0;
	AdamPenalties penalties{1e-6f, 10.0f};
	const MainAdamTensors* registered_model = nullptr;
	int64_t registered_gaussians = 0;
	std::vector<AdamStepRates> schedule;

	void bindLearningRates(const std::vector<double>& xyz, double f_dc, double f_rest, double opacity,
		const std::vector<double>& scaling, const std::vector<double>& rotation);
	AdamStepRates ratesAt(int64_t step, int64_t moments_zeroed_step) const;
	void invalidateGaussians() { registered_model = nullptr; }
};

struct ShAdamTensors {
	igs::Tensor parameter, moments, exponents;
};

}

struct EmaSchedule
{
	EmaSchedule(double beta, int64_t window_steps, double residual_budget);

	int64_t window_steps;
	int64_t segment_steps = 0;
	std::vector<float> update_weights, commit_weights;
};

struct AdamRegistration
{
	std::array<void*, ADAM::kGroups> params{};
	std::array<void*, ADAM::kGroups> moments{};
	std::array<void*, ADAM::kGroups> exponents{};
	const instantgs::MainAdamSteps* steps = nullptr;
	std::array<AdamGroupTensors, 3> owners;
};

struct AdamBinding
{
	int* entropy_counts = nullptr;
	float* entropy_reciprocals = nullptr;
	igs::Tensor densification_stats;
	int entropy_slot = -1;
};

struct EmaBinding
{
	igs::Tensor opacity, scaling, residual_opacity, residual_scaling;
	std::shared_ptr<const EmaSchedule> schedule;
	int64_t steps = 0;
	int64_t base_step = 0;
	bool configured = false;
};

struct OptimizerCheckpoint
{
	int64_t tail_steps = 0;
	int entropy_last = -1;
	int entropy_slot = -1;
};

struct Optimizer
{
	AdamRegistration registration;
	EmaBinding ema;
	igs::Tensor entropy_counts, entropy_reciprocals;
	int entropy_last_slot = -1;
	ShAdamState sh{};
	std::array<igs::Tensor, 3> sh_owners;
	AdamBinding binding;
	AdamStep step{};

	int* entropyCountsSlot(int slot) { return entropy_counts.data_ptr<int>() + int64_t{slot} * kMaxBatchViews; }
	float* entropyReciprocalSlot(int slot)
	{
		return entropy_reciprocals.data_ptr<float>() + int64_t{slot} * kMaxBatchViews;
	}

	void registerGaussians(const instantgs::MainAdamTensors& model, int64_t gaussian_count,
		instantgs::MainAdamSteps& steps);
	void registerSh(const instantgs::ShAdamTensors& model, int64_t gaussian_count, const instantgs::MainAdamSteps& steps);
	OptimizerCheckpoint bindStep(const MainAdamBindArgs& bind);
	void consumeStep();
	void unbindStep()
	{
		binding = AdamBinding{};
		step = AdamStep{};
	}
	void clearSh();
	void restore(const OptimizerCheckpoint& checkpoint);
	bool needsEmaRebase() const
	{
		return ema.schedule && ema.steps < ema.schedule->window_steps &&
			ema.steps - ema.base_step == ema.schedule->segment_steps;
	}
	void rebaseEma();
	void startEma(const igs::Tensor& opacity, const igs::Tensor& scaling,
		const std::shared_ptr<const EmaSchedule>& schedule);
	void finishEma();
};
