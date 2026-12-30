#include "NativeBuffer.h"
// Modified for Spirula Studio: native CUDA storage and execution.
#include <cuda_runtime_api.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include "training/optimizer.h"
#include "training/storage/storage.h"

namespace
{
AdamStepRates adamStepRates(const std::array<double, ADAM::kGroups>& lrs, double sh_lr,
	double beta1, double beta2, int64_t step)
{
	const double correction1 = 1.0 - std::pow(beta1, step);
	const double correction2_sqrt = std::sqrt(1.0 - std::pow(beta2, step));
	AdamStepRates rates;
	for (int group = 0; group < ADAM::kGroups; ++group)
		rates.step_sizes[group] = static_cast<float>(lrs[group] / correction1);
	rates.mean_lr = static_cast<float>(lrs[ADAM::kXyz]);
	rates.rotation_lr = static_cast<float>(lrs[ADAM::kRotation]);
	rates.opacity_lr = static_cast<float>(lrs[ADAM::kOpacity]);
	rates.scale_lr = static_cast<float>(lrs[ADAM::kScale]);
	rates.sh_step = static_cast<float>(sh_lr / correction1);
	rates.inv_bias_correction2_sqrt = static_cast<float>(1.0 / correction2_sqrt);
	return rates;
}

void unbindEmaFromStep(AdamStep& step)
{
	step.ema_opacity = nullptr;
	step.ema_scaling = nullptr;
	step.ema_weight = 0.0f;
}

}

void Optimizer::consumeStep()
{
	if (ema.configured)
	{
		ema.steps += 1;
		ema.configured = false;
	}
}

void Optimizer::restore(const OptimizerCheckpoint& checkpoint)
{
	if (checkpoint.entropy_slot >= 0)
		SS_IGS_CUDA(cudaMemsetAsync(entropyCountsSlot(checkpoint.entropy_slot), 0,
			kMaxBatchViews * sizeof(int), cudaStreamDefaultPtr()));
	entropy_last_slot = checkpoint.entropy_last;
	ema.steps = checkpoint.tail_steps;
	ema.configured = false;
	unbindStep();
}

namespace
{

constexpr int64_t kEntropyCountWords = 2 * kMaxBatchViews;

void bindEntropyCounters(Optimizer& optimizer, AdamBinding& next)
{
	if (!optimizer.entropy_counts.defined())
	{
		optimizer.entropy_counts = igs::empty({kEntropyCountWords},
			igs::TensorOptions().dtype(igs::kInt));
		optimizer.entropy_reciprocals = igs::empty({kEntropyCountWords},
			optimizer.entropy_counts.options().dtype(igs::kFloat));
		STORAGE::ZeroTensorsCUDA({optimizer.entropy_counts});
		optimizer.entropy_last_slot = -1;
	}
	const int slot = optimizer.entropy_last_slot == 0 ? 1 : 0;
	next.entropy_slot = slot;
	next.entropy_counts = optimizer.entropyCountsSlot(slot);
	next.entropy_reciprocals = optimizer.entropyReciprocalSlot(slot);
}

AdamStep adamStepConfig(const AdamRegistration& reg, const MainAdamBindArgs& bind, const AdamBinding& buffers)
{
	const auto& rates = bind.rates;
	AdamStep config{};
	config.xyz_param = static_cast<float*>(reg.params[ADAM::kXyz]);
    config.position_moments = static_cast<float2*>(reg.moments[ADAM::kXyz]);
	config.dc_param = static_cast<float*>(reg.params[ADAM::kDc]);
	config.sh_state = static_cast<unsigned int*>(reg.moments[ADAM::kDc]);
	config.sh_exponents = static_cast<signed char*>(reg.exponents[ADAM::kDc]);
	config.opacity_param = static_cast<float*>(reg.params[ADAM::kOpacity]);
	config.opacity_moments = static_cast<float2*>(reg.moments[ADAM::kOpacity]);
	config.scale_param = static_cast<float*>(reg.params[ADAM::kScale]);
	config.scale_moments = static_cast<float2*>(reg.moments[ADAM::kScale]);
	config.rotation_param = static_cast<float*>(reg.params[ADAM::kRotation]);
	config.rotation_moments = static_cast<float2*>(reg.moments[ADAM::kRotation]);
	config.sparse = bind.sparse ? 1 : 0;
	config.entropy_reciprocals = buffers.entropy_reciprocals;
	config.densification_stats = buffers.densification_stats.defined()
		? reinterpret_cast<DensificationStats*>(buffers.densification_stats.data_ptr<int>()) : nullptr;
	config.entropy_weight = static_cast<float>(bind.entropy_weight);
	config.penalties = reg.steps->penalties;
	config.xyz_step = rates.mean_lr;
	config.dc_step = rates.step_sizes[ADAM::kDc];
	config.opacity_step = rates.opacity_lr;
	config.scale_step = rates.scale_lr;
	config.rotation_step = rates.rotation_lr;
	config.beta1 = static_cast<float>(reg.steps->beta1);
	config.beta2 = static_cast<float>(reg.steps->beta2);
	config.eps = static_cast<float>(reg.steps->eps);
	config.dc_eps = config.eps;
	config.inv_bias_correction2_sqrt = rates.inv_bias_correction2_sqrt;
	config.adam_step = static_cast<unsigned int>(bind.step);
	config.sh_step = rates.sh_step;
	return config;
}

void bindEmaToStep(EmaBinding& tail, AdamStep& config)
{
	tail.configured = tail.opacity.defined();
	if (tail.configured)
	{
		config.ema_opacity = static_cast<EmaResidual*>(tail.residual_opacity.data_ptr());
		config.ema_scaling = static_cast<EmaResidual*>(tail.residual_scaling.data_ptr());
		config.ema_weight = tail.schedule->update_weights[tail.steps - tail.base_step];
	}
}

}

void Optimizer::rebaseEma()
{
	const float weight = ema.schedule->commit_weights[ema.steps - ema.base_step];
	ADAM::rescaleEma(static_cast<EmaResidual*>(ema.residual_opacity.data_ptr()),
		static_cast<EmaResidual*>(ema.residual_scaling.data_ptr()), ema.residual_opacity.size(0), weight,
		cudaStreamDefaultPtr());
	ema.base_step = ema.steps;
}

OptimizerCheckpoint Optimizer::bindStep(const MainAdamBindArgs& bind)
{
	AdamBinding next;
	if (bind.entropy_weight != 0.0)
		bindEntropyCounters(*this, next);
	if (bind.densification_stats.defined() && bind.densification_stats.numel() != 0)
		next.densification_stats = bind.densification_stats;
	const OptimizerCheckpoint checkpoint{ema.steps, entropy_last_slot, next.entropy_slot};
	binding = std::move(next);
	step = adamStepConfig(registration, bind, binding);
	bindEmaToStep(ema, step);
	return checkpoint;
}

void Optimizer::registerGaussians(const instantgs::MainAdamTensors& model, int64_t gaussian_count,
	instantgs::MainAdamSteps& steps)
{
	const auto& [params, moments, exponents] = model;
	AdamRegistration reg;
	for (int group = 0; group < ADAM::kGroups; ++group)
	{
		reg.params[group] = params[group].data_ptr();
		reg.moments[group] = moments[group].data_ptr();
		reg.exponents[group] = exponents[group].data_ptr();
	}
	reg.steps = &steps;
	reg.owners = {params, moments, exponents};
	registration = std::move(reg);
	steps.registered_model = &model;
	steps.registered_gaussians = gaussian_count;
}

EmaSchedule::EmaSchedule(double beta, int64_t window_steps, double residual_budget) : window_steps(window_steps)
{
	if (beta == 0.0 || window_steps == 0)
		return;
	const double step_beta = static_cast<float>(beta);
	const double max_weight = kHalfMaxFinite / residual_budget;
	segment_steps = 1 + static_cast<int64_t>(std::log(max_weight) / -std::log(step_beta));
	const int64_t weight_count = std::min(window_steps, segment_steps);
	update_weights.resize(weight_count);
	commit_weights.resize(weight_count + 1);
	for (int64_t offset = 0; offset < weight_count; ++offset)
		update_weights[offset] = static_cast<float>(std::pow(step_beta, -offset));
	for (int64_t offset = 0; offset <= weight_count; ++offset)
		commit_weights[offset] = static_cast<float>(std::pow(step_beta, offset));
}

void Optimizer::startEma(const igs::Tensor& opacity, const igs::Tensor& scaling,
	const std::shared_ptr<const EmaSchedule>& schedule)
{
	EmaBinding next;
	next.opacity = opacity;
	next.scaling = scaling;
	next.schedule = schedule;
	constexpr auto dtype = igs::kHalf;
	const auto stream = cudaStreamDefaultPtr();
	next.residual_opacity = igs::empty_like(opacity, opacity.options().dtype(dtype));
	next.residual_scaling = igs::empty_like(scaling, scaling.options().dtype(dtype));
	for (const auto* residual : {&next.residual_opacity, &next.residual_scaling})
		SS_IGS_CUDA(cudaMemsetAsync(residual->data_ptr(), 0, residual->nbytes(), stream));
	ema = std::move(next);
	unbindEmaFromStep(step);
}

void Optimizer::finishEma()
{
	auto& tail = ema;
	if (!tail.opacity.defined())
		return;
	if (tail.steps != 0)
		ADAM::commitEma(tail.opacity.data_ptr<STORAGE::Parameter>(), tail.scaling.data_ptr<STORAGE::Parameter>(),
			static_cast<const EmaResidual*>(tail.residual_opacity.data_ptr()),
			static_cast<const EmaResidual*>(tail.residual_scaling.data_ptr()), tail.opacity.size(0),
			tail.schedule->commit_weights[tail.steps - tail.base_step], cudaStreamDefaultPtr());
	unbindEmaFromStep(step);
	ema = EmaBinding{};
}

namespace instantgs {

AdamStepRates MainAdamSteps::ratesAt(int64_t step, int64_t moments_zeroed_step) const
{
	auto rates = schedule.at(step);
	if (!moments_zeroed_step) return rates;
	// Keep the global learning rate decay, restart only the bias corrections.
	const auto age = step - moments_zeroed_step;
	const float correction = float((1. - std::pow(beta1, step)) / (1. - std::pow(beta1, age)));
	for (float& size : rates.step_sizes) size *= correction;
	rates.sh_step *= correction;
	rates.inv_bias_correction2_sqrt = schedule.at(age).inv_bias_correction2_sqrt;
	return rates;
}

void MainAdamSteps::bindLearningRates(const std::vector<double>& xyz, double f_dc, double f_rest, double opacity,
	const std::vector<double>& scaling, const std::vector<double>& rotation)
{
	const size_t count = xyz.size();
	schedule.resize(count);
	for (size_t step = 1; step < count; ++step)
	{
		std::array<double, ADAM::kGroups> lrs;
		lrs[ADAM::kXyz] = xyz[step];
		lrs[ADAM::kDc] = f_dc;
		lrs[ADAM::kOpacity] = opacity;
		lrs[ADAM::kScale] = scaling[step];
		lrs[ADAM::kRotation] = rotation[step];
		schedule[step] = adamStepRates(lrs, f_rest, beta1, beta2, step);
	}
}

}

void Optimizer::registerSh(const instantgs::ShAdamTensors& model, int64_t gaussian_count,
	const instantgs::MainAdamSteps& steps)
{

	const auto& [param, moments, exponents] = model;
	sh_owners = {param, moments, exponents};
	sh.param = static_cast<signed char*>(param.data_ptr());
	sh.state = static_cast<unsigned int*>(moments.data_ptr());
	sh.exponents = static_cast<signed char*>(exponents.data_ptr());
	sh.gaussian_count = static_cast<int>(gaussian_count);
	sh.beta1 = static_cast<float>(steps.beta1);
	sh.beta2 = static_cast<float>(steps.beta2);
	sh.eps = static_cast<float>(steps.eps);
}

void Optimizer::clearSh()
{
	sh = {};
	sh_owners = {};
}
