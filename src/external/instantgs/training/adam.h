// Modified for Spirula Studio. See README.md for the integration and upstream revision.
#pragma once
#include <cuda_fp16.h>
#include <cuda_runtime_api.h>
#include "common/formats.h"
#include "backend/api/Instant.h"

constexpr int kAdamStreamShRoot = 0;
constexpr unsigned int kAdamRgbStreamStride = 3;
constexpr int kAdamStreamShRest = 128;
constexpr int kAdamStreamDc = 72;
constexpr int kGatherStreamShRoot = 256;
constexpr int kGatherStreamShRest = 288;
constexpr int kGatherStreamMainRoot = 336;

namespace ADAM
{
enum Group : int { kXyz, kDc, kOpacity, kScale, kRotation, kGroups };
}

struct ShAdamState
{
	STORAGE::ShRestValue* param;
	STORAGE::AdamRgbBits* state;
	STORAGE::AdamExponent* exponents;
	int gaussian_count;
	float beta1;
	float beta2;
	float eps;
};

struct GeometryAdam {
    static constexpr float beta1 = .9f, beta2 = .999f, eps = 1.e-15f;
};

struct DensificationStats
{
	float xyz_gradient_accum, xyz_gradient_accum_abs;
	uint32_t denom : 16, ever_visible : 1, supported_steps : 2, detail : 13;
	uint32_t moment_start_step;
	uint32_t last_hit;
	uint32_t detail_hits;
	float max_weight, screen_sigma;
};
static_assert(sizeof(DensificationStats) == kDensificationStatsWords * sizeof(int), "DensificationStats row width");

using EmaResidual = __half;

struct AdamPenalties
{
	float entropy_probability_cutoff;
	float normalized_penalty_limit;
};

// Modified for Spirula Studio to accumulate world-space supervision.
struct BatchGradient {
    // A warp can read all activity flags without touching any FP32 payload.
    float4 *xyz_opacity, *rotation, *scale_nearest;
    float* dc;
    unsigned char* flags;
    enum : unsigned { Update = 1, Supported = 2, Color = 4, RadiusOnly = 8 };
};


struct Mean2DConicOpacity;
struct AdamStep
{
    BatchGradient batch;
    float3* batch_sh;
    int total_views;
    bool partial, first;
    const float *aux_xyz, *aux_rot, *aux_scale, *aux_opacity;
    const float *geometry_opacity, *aux_dc, *aux_sh;
    spirula::InstantLoss reg;
    float2* position_moments;
    const float3* ray_xyz;
    float dc_reg, sh_reg;
    int aux_sh_stride;  // Stored float3 coefficients per splat, independent of warmup.
    float max_log_scale, screen_limit, screen_penalty, max_log_screen_shrink;
	STORAGE::Parameter* xyz_param;
	STORAGE::Parameter* dc_param;
	STORAGE::AdamRgbBits* sh_state;
	STORAGE::AdamExponent* sh_exponents;
	STORAGE::Parameter* opacity_param;
	float2* opacity_moments;
	STORAGE::Parameter* scale_param;
	STORAGE::Parameter* rotation_param;
	float2* rotation_moments;
	int sparse;
	bool dc_only = false;
	const float* entropy_reciprocals;
	DensificationStats* densification_stats;
	const DensificationStats* moment_history;
	unsigned int moments_zeroed_step;
	ProjectionRows rows{};
	const Mean2DConicOpacity* projections = nullptr;
	float entropy_weight;
	AdamPenalties penalties;
	float xyz_step;
	float dc_step, dc_eps;
	float opacity_step;
	float2* scale_moments;
	bool reg_rendered_only;
	float scale_step;
	float rotation_step;
	float beta1;
	float beta2;
	float eps;
	float inv_bias_correction2_sqrt;
	unsigned int adam_step;
	float sh_step;
	EmaResidual* ema_opacity;
	EmaResidual* ema_scaling;
	float ema_weight;
};

namespace ADAM
{
void commitEma(float* opacity, float* scaling, const EmaResidual* residual_opacity,
	const EmaResidual* residual_scaling, long long gaussian_count, float weight, cudaStream_t stream);
void rescaleEma(EmaResidual* residual_opacity, EmaResidual* residual_scaling, long long gaussian_count,
	float weight, cudaStream_t stream);
void loadEmaKernels();
}
