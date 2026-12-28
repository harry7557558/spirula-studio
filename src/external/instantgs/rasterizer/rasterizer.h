// Modified for Spirula Studio. See README.md for the integration and upstream revision.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <tuple>
#include <vector>
#include <cuda_fp16.h>
#include <cuda_runtime.h>
#include "common/formats.h"

namespace launch_graph { class List; }
struct RayChannels;
struct AdamStep;
struct ShAdamState;
struct LoadScratch;

struct __align__(8) RGBOpacity
{
	__half2 rg;
	__half2 bo;
};
static_assert(sizeof(RGBOpacity) == 8, "RGBOpacity must stay an 8B record");

struct __align__(16) Mean2DConicOpacity
{
	float2 xy;
	__half2 conic_ab;
	__half2 conic_c_opacity;
};
static_assert(sizeof(Mean2DConicOpacity) == 16, "Mean2DConicOpacity must stay a 16B record");

struct __align__(16) Mean2DConicColorGrad
{
	float2 dL_dmean2D;
	float3 dL_dconic2D;
	float3 dL_dcolors;
};
static_assert(sizeof(Mean2DConicColorGrad) == 32, "Mean2DConicColorGrad must stay a 32B record");

struct ProjectionView {
	const Mean2DConicOpacity* data;
	ProjectionRows rows;
	__device__ const Mean2DConicOpacity& operator[](unsigned i) const { return data[rows(i)]; }
};

namespace projected_grads
{
constexpr int kRecordVectors = sizeof(Mean2DConicColorGrad) / sizeof(float4);
static_assert(kRecordVectors == 2);
constexpr int kRecordFloats = (int)(sizeof(Mean2DConicColorGrad) / sizeof(float));
constexpr int kAbsFloats = 2;
__host__ __device__ __forceinline__ size_t absOffset(const int B, const int P) { return (size_t)B * P * kRecordFloats; }
__host__ __device__ __forceinline__ size_t opacityOffset(const int B, const int P)
{
	return (size_t)B * P * (kRecordFloats + kAbsFloats);
}
__host__ __device__ __forceinline__ size_t atomicFloats(const int B, const int P)
{
	return opacityOffset(B, P) + (size_t)P;
}
}

namespace CudaRasterizer
{
	size_t requiredGeometryStateBytes(size_t Pflat);
	size_t requiredImageStateBytes(int B, int height, int width);
	void drainPairCounts();
	void invalidateBinningCounterReuse();
	void resetRasterizerState();
	void invalidateSortLookbackReuse();
	unsigned int* setPairOverflowReplayEnabled(bool on, cudaStream_t stream);
	void abortPairOverflowReplay() noexcept;
	unsigned int* trainingCapacityFaultWord();
	struct PairOverflow { int64_t call; };
	int64_t checkPairOverflow();
	unsigned visibleProjections(int views, int slot);
	void clearPairOverflow(cudaStream_t stream);
	bool trainingOverflowed();

	struct GeometryStatisticsView
	{
		const Mean2DConicOpacity* means2D_conic_opacity;
		const uint32_t* visibility_filter_bits;
	};

	GeometryStatisticsView geometryStatisticsView(char* geom_chunk, size_t Pflat);
	const uint32_t* geometryVisibilityWords(char* geom_chunk, size_t Pflat);

	struct BackwardVariant
	{
		int64_t batch;
		bool abs_grad, cov2D;
		auto key() const { return std::tie(batch, abs_grad, cov2D); }
		bool operator==(const BackwardVariant& other) const { return key() == other.key(); }
	};

	void prepareTrainingRoutes(int device, const std::vector<BackwardVariant>& variants);
	void prewarmForward(int views, const LoadScratch& scratch);
	void prewarmBackward(int device, int views, bool abs_grad, bool statistics);
	void prewarmEntropy();
	void setRenderBackground(int device, float red, float green, float blue);

	void clearProjectedGrads(int B, int P, const unsigned int* visibility_filter_bits, float* projected_grads,
		float2* dL_dmean2D_abs, int* entropy_counts, int* entropy_reset, float* entropy_reciprocals,
		cudaStream_t stream, launch_graph::List* record, ProjectionRows rows = {});

	class Rasterizer
	{
	public:
		struct Cameras
		{
			int B;
			const float* viewmatrix;
			const float* campos;
			const float* tan_fovx;
			const float* tan_fovy;
			CameraImageIndices image_indices;
			float depth_scale = 0.0f;
			const float2* centres = nullptr;
			const float* fisheye = nullptr;
		};

		struct GaussianInputs
		{
			int P, D;
			const float* means3D;
			const float* dc;
			const signed char* sh_rest;
			const float* opacities;
			const float* scales;
			const float* rotations;
			float compact_box_mult;
			ProjectionRows rows{};
		};

		struct ImageSettings
		{
			int width, height;
			const float* background;
			const RayChannels* fused = nullptr;
			DetailPass detail{};
		};

		template <typename Buffer>
		struct StateBuffers
		{
			Buffer geometry, binning, image, sample;
		};

		using ResizeBuffer = std::function<char*(size_t)>;
		using ResizeBuffers = StateBuffers<ResizeBuffer>;

		struct TileOrder
		{
			uint32_t* cache[kMaxBatchViews];
			uint32_t* target[kMaxBatchViews];
			bool ready[kMaxBatchViews];
			bool stale[kMaxBatchViews];
		};

		struct ForwardResult {
			int sort_capacity;
			int bucket_word;
			int pair_slot;  // Readback sequence, or -1 when absent.
			int render_record;
			int projection_record;
		};

		static ForwardResult forward(const ResizeBuffers& buffers, const Cameras& cams,
			const GaussianInputs& scene, const ImageSettings& image, __half* out_color, float* cov2D_depth,
			const TileOrder& order, int64_t training_sequence, int device,
			cudaStream_t stream, launch_graph::List& pending);

		static void backward(const Cameras& cams, const GaussianInputs& scene, const ImageSettings& image,
			int sort_capacity, int bucket_word, const unsigned int* visibility_filter_bits, StateBuffers<char*> buffers,
			const __half2* out_color, const uint32_t* dL_dpixels_px2, float* dL_dmean2D_conic_color,
			float* dL_dmean2D_abs, float* dL_dopacity, float* cov2D_depth, int pair_slot,
			const ShAdamState& sh, const AdamStep& step, uint32_t freq_transmittance_gate, int device,
			cudaStream_t stream, launch_graph::List* record);

		template <FORWARD::Variant VARIANT>
		static void fillBackground(int width, int height, const float* background, void* out_color, cudaStream_t stream);

		template <FORWARD::Variant VARIANT>
		static void forwardRender(const ResizeBuffers& buffers, const Cameras& cams,
			const GaussianInputs& scene, const ImageSettings& image, void* out_color,
			int device, cudaStream_t stream);

		// Draws once and returns its pair slot (-1: none); a slot that renderOverflowed reports needs forwardRender.
		static int forwardRenderDeferred(const ResizeBuffers& buffers, const Cameras& cams, const GaussianInputs& scene,
			const ImageSettings& image, void* out_color, int device, cudaStream_t stream);
		static bool renderOverflowed(int slot);
	};
}
