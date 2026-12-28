// Modified for Spirula Studio. See README.md for the integration and upstream revision.
#include "training/storage/storage.cuh"
#include "training/densification/densification_kernels.h"
#include "training/adam.cuh"
#include "common/cuda.cuh"
#include "common/overflow.cuh"
#include <cmath>
REGISTER_PAIR_OVERFLOW_TU
namespace STORAGE
{
namespace
{
template <typename Plan, typename Block>
__device__ __forceinline__ int fieldOf(const Plan& plan, const Block block)
{
	int lo = 0, hi = plan.count;
	while (lo + 1 < hi)
	{
		const int mid = (lo + hi) >> 1;
		if (plan.fields[mid].block_begin <= block) lo = mid;
		else hi = mid;
	}
	return lo;
}

template <bool ZERO>
__device__ __forceinline__ void storeChunk(unsigned char* dst, const unsigned char* src, const unsigned int chunk)
{
	switch (chunk)
	{
	case 16:
		*reinterpret_cast<uint4*>(dst) = ZERO ? make_uint4(0u, 0u, 0u, 0u) : *reinterpret_cast<const uint4*>(src);
		break;
	case 8:
		*reinterpret_cast<unsigned long long*>(dst) = ZERO ? 0ull : *reinterpret_cast<const unsigned long long*>(src);
		break;
	case 4: *reinterpret_cast<unsigned int*>(dst) = ZERO ? 0u : *reinterpret_cast<const unsigned int*>(src); break;
	case 2: *reinterpret_cast<unsigned short*>(dst) = ZERO ? 0 : *reinterpret_cast<const unsigned short*>(src); break;
	default: *dst = ZERO ? 0 : *src; break;
	}
}

__device__ __forceinline__ void zeroByteRange(uintptr_t begin, size_t bytes, unsigned int window)
{
	zeroWindow16(begin, begin + bytes, window);
}

__device__ __forceinline__ void zeroFieldWindow(const ZeroPlan& plan, const long long block)
{
	const ZeroField field = plan.fields[fieldOf(plan, block)];
	const long long w = (block - field.block_begin) * blockDim.x + threadIdx.x;
	const uintptr_t begin = reinterpret_cast<uintptr_t>(field.data);
	if (w < zeroWindows16(begin, field.elements))
		zeroByteRange(begin, (uintptr_t)field.elements * 4u, (unsigned int)w);
}

__global__ void __launch_bounds__(kZeroTensorThreads) zeroTensorsCUDA(const ZeroPlan plan)
{
	zeroFieldWindow(plan, blockIdx.x);
}

constexpr int kEncodeMomentResetThreads = 256;

__global__ void __launch_bounds__(kEncodeMomentResetThreads) encodeMomentResetIndicesCUDA(
	const long long* __restrict__ indices, const unsigned int moment_reset_from, const unsigned int m, long long* __restrict__ out)
{
	const unsigned int i = (unsigned int)cg::this_grid().thread_rank();
	if (i >= m) return;
	const long long v = indices[i];
	out[i] = (v >= (long long)moment_reset_from) ? ~v : v;
}

struct GatherSource
{
	unsigned int gaussian;
	bool live, zero;
	long long source;
};
__device__ __forceinline__ GatherSource gatherSource(const long long* __restrict__ indices, const unsigned int m,
	const unsigned int block_first_gaussian, const int lane, const bool moment_reset)
{
	GatherSource g;
	g.gaussian = block_first_gaussian + (unsigned int)lane;
	g.live = g.gaussian < m;
	const long long v = g.live ? indices[g.gaussian] : 0ll;
	g.zero = !g.live || (moment_reset && v < 0);
	g.source = v < 0 ? ~v : v;
	return g;
}

__device__ __forceinline__ void shAdamGatherWarp(const unsigned int* __restrict__ src_state,
	const signed char* __restrict__ src_exponents, unsigned int* __restrict__ dst_state,
	signed char* __restrict__ dst_exponents, const long long* __restrict__ indices,
	const unsigned int m, const int rows, const bool dc_only, const bool moment_reset, const unsigned int step,
	const unsigned int warp,
	const int lane)
{
	const unsigned int block_first_gaussian = warp * (unsigned int)kExponentBlockGaussians;
	if (block_first_gaussian >= m)
		return;
	const GatherSource src = gatherSource(indices, m, block_first_gaussian, lane, moment_reset);
	const unsigned int gaussian = src.gaussian;
	const bool live = src.live, zero = src.zero;
	const int source = (int)src.source;
	const int source_lane = source & (kExponentBlockGaussians - 1);
	constexpr int z = ADAM::e4m3::kMinBlockExponent;
	unsigned int my_exponent_word = ADAM::e4m3::packExponents(z, z, z, z);
	#pragma unroll 1
	for (int j = 0; j < rows; ++j)
	{
		unsigned int word = 0u, exponents = 0u;
		if (!zero)
		{
			word = dc_only ? src_state[source] : recordRow<ADAM::sh_rest::kStateRows>(src_state, j, source)[source_lane];
			exponents = reinterpret_cast<const unsigned int*>(
				recordRow<ADAM::sh_rest::kExponentRows>(src_exponents, 0, source))[j];
		}
		unsigned int next_exponents;
		const unsigned int next_word = ADAM::e4m3::reblockWord(word, exponents, live,
			roundingUniform(step, kGatherStreamShRoot + j, gaussian), next_exponents);
		if (live) {
			if (dc_only) dst_state[gaussian] = next_word;
			else recordRow<ADAM::sh_rest::kStateRows>(dst_state, j, gaussian)[lane] = next_word;
		}
		if (lane == j)
			my_exponent_word = next_exponents;
	}
	if (lane < ADAM::sh_rest::kStateRows)
		reinterpret_cast<unsigned int*>(
			recordRow<ADAM::sh_rest::kExponentRows>(dst_exponents, 0, block_first_gaussian))[lane] = my_exponent_word;
}

__device__ __forceinline__ void shRestGatherWarp(const MomentResetField& field,
	const long long* __restrict__ indices,
	const ShRestSourceMap& sh_rest_sources, const unsigned int m, const unsigned int step, const unsigned int warp)
{
	const int coefficients = (int)field.coefficients;
	const int lane = (int)(threadIdx.x & 31);
	const unsigned int block_first_gaussian = warp * (unsigned int)kExponentBlockGaussians;
	const bool live = block_first_gaussian + lane < m;
	const long long v = live ? indices[block_first_gaussian + lane] : 0ll;
	long long gaussian = v < 0 ? ~v : v;
	if (gaussian >= sh_rest_sources.append_start)
	{
		const long long j = gaussian - sh_rest_sources.append_start;
		gaussian = j < sh_rest_sources.clone_count ? sh_rest_sources.clone_sources[j]
			: sh_rest_sources.split_parents[j - sh_rest_sources.clone_count];
	}
	const ShRestReader source(reinterpret_cast<const signed char*>(field.src), (int)gaussian);
	signed char* const dst = reinterpret_cast<signed char*>(field.dst);
	unsigned int word = lane < coefficients ? 0u : (unsigned int)(ADAM::shRestExponent(0.0f) & 0xff) * 0x010101u;
	#pragma unroll 1
	for (int c = 0; c < coefficients; ++c)
	{
		const vec3 value = live ? source[c] : vec3(0.0f);
		signed char sh_rest[3];
		word |= quantizeShCoefficient<false, kGatherStreamShRest>(
			[&](int k) { return value[k]; }, live, lane == c, step, c, block_first_gaussian + lane, sh_rest);
		if (live)
		{
			signed char* const coefficient = shRestRow(dst, c, block_first_gaussian);
			reinterpret_cast<unsigned short*>(coefficient)[lane] = packShRedGreen(sh_rest[0], sh_rest[1]);
			coefficient[kShBlueOffset + lane] = sh_rest[2];
		}
	}
	if (lane < kShRestCoefficients)
		reinterpret_cast<unsigned int*>(recordRow<kShRestRows>(dst, kShRestValues, block_first_gaussian))[lane] = word;
}

template <bool SH_ADAM>
__global__ void __launch_bounds__(kGatherGaussiansThreads) gatherGaussiansCUDA(
	const typename GatherPlanOf<SH_ADAM>::type plan, const long long* __restrict__ indices, const unsigned int m,
	const ShRestSourceMap sh_rest_sources, const unsigned int step)
{
	const int field_index = fieldOf(plan, blockIdx.x);
	const auto field = plan.fields[field_index];
	const unsigned int linear = (blockIdx.x - field.block_begin) * blockDim.x + threadIdx.x;
	if (linear >= field.total) return;
	if constexpr (SH_ADAM)
	{
		if (field_index == plan.sh_adam_field)
		{
			shAdamGatherWarp(reinterpret_cast<const unsigned int*>(field.src), plan.sh_adam_src_exponents,
				reinterpret_cast<unsigned int*>(field.dst), plan.sh_adam_dst_exponents, indices, m,
				(int)field.coefficients + 1, field.element_bytes == sizeof(unsigned int), field.mode != GatherMode::Copy, step,
				linear >> 5, (int)(threadIdx.x & 31));
			return;
		}
	}
	if (field.mode == GatherMode::ShRest)
		return shRestGatherWarp(field, indices, sh_rest_sources, m, step, linear >> 5);
	if (field.mode == GatherMode::ResetGradientWindow || field.mode == GatherMode::ResetStructureWindow)
	{
		const long long index = indices[linear];
		DensificationStats next{};
		if (index < 0) {
			// Only new rows start a new Adam history.
			next.moment_start_step = step;
		}
		else
		{
			const auto& prev = reinterpret_cast<const DensificationStats*>(field.src)[index];
			next.ever_visible = field.mode == GatherMode::ResetGradientWindow && prev.ever_visible;
			next.moment_start_step = prev.moment_start_step;
			next.last_hit = prev.last_hit;
			next.max_weight = prev.max_weight * .95f;
		}
		reinterpret_cast<DensificationStats*>(field.dst)[linear] = next;
		return;
	}
	unsigned int element;
	const unsigned int i = divide(linear, field.chunks_per_gaussian, element);
	const long long v = indices[i];
	const unsigned int gaussian = (unsigned int)(v < 0 ? ~v : v);
	unsigned char* dst = field.dst + (size_t)i * field.element_bytes + (size_t)element * field.chunk;
	if (field.mode == GatherMode::ZeroResetGaussians && v < 0)
		storeChunk<true>(dst, nullptr, field.chunk);
	else
		storeChunk<false>(dst, field.src + (size_t)gaussian * field.element_bytes + (size_t)element * field.chunk,
			field.chunk);
}

template <int C>
__device__ __forceinline__ void adamGatherWarp(const AdamGatherPair& pair, const long long* __restrict__ indices,
	const unsigned int m, const unsigned int step, const int stream, const unsigned int warp, const int lane)
{
	const unsigned int block_first_gaussian = warp * (unsigned int)kExponentBlockGaussians;
	if (block_first_gaussian >= m)
		return;
	const GatherSource src = gatherSource(indices, m, block_first_gaussian, lane, pair.moment_reset != 0);
	const unsigned int gaussian = src.gaussian;
	const bool live = src.live, zero = src.zero;
	const long long source = src.source;
	uint2 record = make_uint2(0u, 0u);
	std::make_unsigned_t<STORAGE::AdamElementWord> word[C];
	#pragma unroll
	for (int k = 0; k < C; ++k)
		word[k] = 0;
	if (!zero)
	{
		record = ADAM::main_groups::loadGroupExponents(pair.src_exponents, exponentBlockFirstGaussian(source));
		#pragma unroll
		for (int k = 0; k < C; ++k)
			word[k] = pair.src_words[source * C + k];
	}
	int m1_exponents[ADAM::main_groups::kMaxComponents] = {0, 0, 0, 0};
	int root_exponents[ADAM::main_groups::kMaxComponents] = {0, 0, 0, 0};
	#pragma unroll
	for (int k = 0; k < C; ++k)
	{
		float moment1, root;
		ADAM::main_groups::dequantize(word[k], record, k, moment1, root);
		m1_exponents[k] = ADAM::e4m3::blockExponent(warpMaxAbsLive(moment1, live));
		root_exponents[k] = ADAM::e4m3::blockExponent(warpMaxAbsLive(root, live));
		const float root_scaled = ADAM::e4m3::roundStochasticNonNegative(
			__fmul_rn(root, ADAM::e4m3::pow2(-root_exponents[k])), roundingUniform(step, stream + k, gaussian));
		if (live)
			pair.dst_words[(long long)gaussian * C + k] = ADAM::main_groups::quantize(moment1, m1_exponents[k],
				root_scaled);
	}
	if (lane == 0)
		ADAM::main_groups::storeGroupExponents(pair.dst_exponents, block_first_gaussian,
			make_uint2(
				ADAM::main_groups::packExponents(m1_exponents[0], m1_exponents[1], m1_exponents[2], m1_exponents[3]),
				ADAM::main_groups::packExponents(root_exponents[0], root_exponents[1],
					root_exponents[2], root_exponents[3])));
}

__global__ void __launch_bounds__(kGatherAdamThreads) gatherGaussianAdamStatesCUDA(const AdamGatherPlan plan,
	const long long* __restrict__ indices, const unsigned int m, const unsigned int step)
{
	int p = 0;
	while (p + 1 < plan.count && plan.fields[p + 1].block_begin <= blockIdx.x)
		++p;
	const AdamGatherPair pair = plan.fields[p];
	const unsigned int warp = (blockIdx.x - pair.block_begin) * (blockDim.x >> 5) + (threadIdx.x >> 5);
	const int lane = (int)(threadIdx.x & 31);
	const int stream = kGatherStreamMainRoot + 4 * p;
	switch (pair.components)
	{
	case 1: adamGatherWarp<1>(pair, indices, m, step, stream, warp, lane); break;
	case 3: adamGatherWarp<3>(pair, indices, m, step, stream, warp, lane); break;
	default: adamGatherWarp<4>(pair, indices, m, step, stream, warp, lane); break;
	}
}

__global__ void __launch_bounds__(kCopyStorageThreads) copyStorageRangeCUDA(const CopyStorageRangeField field)
{
	const unsigned int linear = blockIdx.x * blockDim.x + threadIdx.x;
	if (linear >= field.total) return;
	const unsigned long long byte_offset = (unsigned long long)linear * field.chunk;
	unsigned char* dst = field.dst + byte_offset;
	if (byte_offset >= field.copy_bytes)
	{
		storeChunk<true>(dst, nullptr, field.chunk);
		return;
	}
	const unsigned char* src = field.src + byte_offset;
	if (byte_offset + field.chunk <= field.copy_bytes)
	{
		storeChunk<false>(dst, src, field.chunk);
		return;
	}
	for (unsigned int k = 0; k < field.chunk; ++k)
		dst[k] = byte_offset + k < field.copy_bytes ? src[k] : (unsigned char)0;
}

__global__ void __launch_bounds__(kCompactProbeThreads) compactProbeTensorsCUDA(const CompactProbeTensorsPlan plan,
	int* __restrict__ slot, const unsigned int n, const unsigned int tail_slots, const unsigned int gather_blocks)
{
	if (blockIdx.x < gather_blocks)
	{
		const unsigned int i = (unsigned int)cg::this_grid().thread_rank();
		if (i >= n) return;
		const size_t source_slot = (size_t)(unsigned int)slot[i];
		for (int f = 0; f < plan.count; ++f)
		{
			const CompactProbeTensorsField field = plan.fields[f];
			for (unsigned int b = 0; b < field.element_bytes; b += field.chunk)
				storeChunk<false>(field.dst + (size_t)i * field.element_bytes + b,
					field.src + source_slot * field.element_bytes + b, field.chunk);
		}
		slot[i] = (int)i;
		return;
	}
	const unsigned int block = blockIdx.x - gather_blocks;
	const CompactProbeTensorsField field = plan.fields[fieldOf(plan, block)];
	const unsigned int w = (block - field.block_begin) * blockDim.x + threadIdx.x;
	if (w >= field.total) return;
	const uintptr_t begin = reinterpret_cast<uintptr_t>(field.dst) + (size_t)n * field.element_bytes;
	zeroByteRange(begin, (size_t)tail_slots * field.element_bytes, w);
}

template <bool CEILING>
__global__ void __launch_bounds__(kOpacityUpdateThreads) updateOpacityAndZeroMomentsCUDA(
	const ZeroPlan plan, const unsigned int value_blocks, float* __restrict__ opacity, const float value,
	const unsigned int n, int* __restrict__ slot)
{
	if constexpr (!CEILING)
		if (pair_overflow::overflowed())
			return;
	if (blockIdx.x < value_blocks)
	{
		const unsigned int i = (unsigned int)cg::this_grid().thread_rank();
		if (i >= n) return;
		if constexpr (CEILING)
		{
			const float s = sigmoidApprox(opacity[i]);
			opacity[i] = logitApprox(minPropagateNaN(s, value));
			if (slot != nullptr) slot[i] = (int)i;
		}
		else
		{
			opacity[i] = logitApprox(sigmoidApprox(opacity[i]) * value);
		}
		return;
	}
	zeroFieldWindow(plan, blockIdx.x - value_blocks);
}

constexpr int kAssignProbeThreads = 256;

__global__ void __launch_bounds__(kAssignProbeThreads) assignProbeSlotsCUDA(int* __restrict__ slot,
	const int slot_base, const unsigned int k)
{
	const unsigned int i = (unsigned int)cg::this_grid().thread_rank();
	if (i < k) slot[i] = slot_base + (int)i;
}

__device__ __forceinline__ void zeroShRestGaussian(signed char* __restrict__ sh_rest, const long long r,
	const bool exponents)
{
	const int lane = (int)(r & (kExponentBlockGaussians - 1));
	#pragma unroll
	for (int c = 0; c < kShRestCoefficients; ++c)
	{
		signed char* const coefficient = shRestRow(sh_rest, c, r);
		reinterpret_cast<unsigned short*>(coefficient)[lane] = 0;
		coefficient[kShBlueOffset + lane] = 0;
	}
	if (!exponents) return;
	#pragma unroll
	for (int row = 0; row < kShRestExponentRows; ++row)
	{
		const int word = kShExponentWordsPerRow * row + lane / kShExponentWordBytes;
		recordRow<kShRestRows>(sh_rest, kShRestValues + row, r)[lane] =
			word < kShRestCoefficients && (lane & (kShExponentWordBytes - 1)) < kShChannels
			? (signed char)ADAM::shRestExponent(0.0f) : (signed char)0;
	}
}

template <typename Index>
__device__ __forceinline__ void initializeRotationAndOpacity(float* rotation, float* opacity_logit,
	Index gaussian, const float opacity)
{
	reinterpret_cast<float4*>(rotation)[gaussian] = make_float4(1.0f, 0.0f, 0.0f, 0.0f);
	opacity_logit[gaussian] = logf(__fdiv_rn(opacity, __fsub_rn(1.0f, opacity)));
}

constexpr int kCreateFromPcdThreads = 256;

__global__ void __launch_bounds__(kCreateFromPcdThreads) createFromPcdCUDA(const float* __restrict__ colors,
	const float* __restrict__ dist2, const unsigned int n, const unsigned int gaussian_count, const float min_dist2,
	const float opacity, const float inv_sh_c0,
	float* __restrict__ features_dc, signed char* __restrict__ sh_rest, float* __restrict__ scales,
	float* __restrict__ rots, float* __restrict__ opacity_logits)
{
	const unsigned int gaussian = (unsigned int)cg::this_grid().thread_rank();
	if (gaussian >= gaussian_count) return;
	if (sh_rest) zeroShRestGaussian(sh_rest, gaussian, true);
	if (gaussian >= n) return;
	const float distance2 = dist2[gaussian];
	const float scale = logf(sqrtf(isnan(distance2) ? distance2 : fmaxf(distance2, min_dist2)));
	#pragma unroll
	for (int k = 0; k < 3; ++k)
	{
		features_dc[3 * gaussian + k] = __fmul_rn(__fsub_rn(colors[3 * gaussian + k], 0.5f), inv_sh_c0);
		scales[3 * gaussian + k] = scale;
	}
	initializeRotationAndOpacity(rots, opacity_logits, gaussian, opacity);
}

__device__ __forceinline__ float linspaceAt(const float start, const float end, const float step, const int steps,
	const int i)
{
	return i < steps / 2 ? fmaf(step, (float)i, start) : fmaf(-step, (float)(steps - 1 - i), end);
}

constexpr int kAppendBboxThreads = 256;

__global__ void __launch_bounds__(kAppendBboxThreads) appendBboxFacesCUDA(const BboxFaceGaussians gaussians,
	const float3 low, const float3 high, const int grid, const float opacity)
{
	const unsigned int t = (unsigned int)cg::this_grid().thread_rank();
	const long long r = gaussians.start + t;
	if (r >= gaussians.end) return;
	zeroShRestGaussian(gaussians.sh_rest, r, r >= gaussians.exponent_start);
	const unsigned int cells = (unsigned int)(grid * grid);
	if (t >= STORAGE::kBoxFaces * cells) return;
	const float lo[3] = {low.x, low.y, low.z}, hi[3] = {high.x, high.y, high.z};
	const int face = (int)(t / cells), cell = (int)(t % cells), axis = face >> 1;
	const int a = axis == 0 ? 1 : 0, b = axis == 2 ? 1 : 2;
	float p[3];
	p[axis] = (face & 1) ? hi[axis] : lo[axis];
	p[a] = linspaceAt(lo[a], hi[a], __fdiv_rn(__fsub_rn(hi[a], lo[a]), (float)(grid - 1)), grid, cell / grid);
	p[b] = linspaceAt(lo[b], hi[b], __fdiv_rn(__fsub_rn(hi[b], lo[b]), (float)(grid - 1)), grid, cell % grid);
	const float mean = __fmul_rn(__fadd_rn(__fadd_rn(__fsub_rn(hi[0], lo[0]), __fsub_rn(hi[2], lo[2])),
		__fsub_rn(hi[1], lo[1])), 1.0f / 3.0f);
	const float step = __fmul_rn(mean, __fdiv_rn(1.0f, (float)grid));
	const float scale = logf(sqrtf(__fmul_rn(step, step)));
	#pragma unroll
	for (int k = 0; k < 3; ++k)
	{
		gaussians.xyz[3 * r + k] = p[k];
		gaussians.features_dc[3 * r + k] = 0.0f;
		gaussians.scaling[3 * r + k] = scale;
	}
	initializeRotationAndOpacity(gaussians.rotation, gaussians.opacity, r, opacity);
}

}

void zeroTensors(const ZeroPlan& plan, const unsigned int blocks, const cudaStream_t stream)
{
	launch_graph::launchKernel(stream, zeroTensorsCUDA, blocks, kZeroTensorThreads, 0, plan);
}

void encodeMomentResetIndices(const long long* indices, const unsigned int moment_reset_from,
	const unsigned int m, long long* out, const cudaStream_t stream)
{
	launch_graph::launchKernel(stream, encodeMomentResetIndicesCUDA, blocksFor(m, kEncodeMomentResetThreads),
		kEncodeMomentResetThreads, 0, indices, moment_reset_from, m, out);
}

void gatherGaussians(const MomentResetPlan& plan, const long long* indices, const unsigned int m,
	const ShRestSourceMap& sh_rest_sources, const unsigned int step, const unsigned int blocks,
	const cudaStream_t stream)
{
	launch_graph::launchKernel(stream, gatherGaussiansCUDA<false>, blocks, kGatherGaussiansThreads, 0, plan, indices, m,
		sh_rest_sources, step);
}
void gatherGaussians(const ShAdamMomentResetPlan& plan, const long long* indices, const unsigned int m,
	const ShRestSourceMap& sh_rest_sources, const unsigned int step, const unsigned int blocks,
	const cudaStream_t stream)
{
	launch_graph::launchKernel(stream, gatherGaussiansCUDA<true>, blocks, kGatherGaussiansThreads, 0, plan, indices, m,
		sh_rest_sources, step);
}

void gatherGaussianAdamStates(const AdamGatherPlan& plan, const long long* indices, const unsigned int m,
	const unsigned int step, const unsigned int blocks, const cudaStream_t stream)
{
	launch_graph::launchKernel(stream, gatherGaussianAdamStatesCUDA, blocks, kGatherAdamThreads, 0, plan, indices, m,
		step);
}

void copyStorageRange(const CopyStorageRangeField& field, const unsigned int blocks, const cudaStream_t stream)
{
	launch_graph::launchKernel(stream, copyStorageRangeCUDA, blocks, kCopyStorageThreads, 0, field);
}

void compactProbeTensors(const CompactProbeTensorsPlan& plan, int* slot, const unsigned int n,
	const unsigned int tail_slots,
	const unsigned int gather_blocks, const unsigned int blocks, const cudaStream_t stream)
{
	launch_graph::launchKernel(stream, compactProbeTensorsCUDA, blocks, kCompactProbeThreads, 0, plan, slot, n,
		tail_slots,
		gather_blocks);
}

void updateOpacityAndZeroMoments(bool ceiling, const ZeroPlan& plan, const unsigned int value_blocks,
	float* opacity, const float value, const unsigned int n, int* slot,
	const unsigned int blocks, const cudaStream_t stream)
{
	const auto kernel = ceiling ? updateOpacityAndZeroMomentsCUDA<true> : updateOpacityAndZeroMomentsCUDA<false>;
	launch_graph::launchKernel(stream, kernel, blocks, kOpacityUpdateThreads, 0, plan, value_blocks, opacity, value, n,
		slot);
}

void assignProbeSlots(int* slot, const int slot_base, const unsigned int k, const cudaStream_t stream)
{
	launch_graph::launchKernel(stream, assignProbeSlotsCUDA, blocksFor(k, kAssignProbeThreads), kAssignProbeThreads, 0,
		slot, slot_base, k);
}

void createFromPcd(const float* colors, const float* dist2, const unsigned int n, const unsigned int gaussian_count,
	const float min_dist2, const float opacity, const float inv_sh_c0, float* features_dc, signed char* sh_rest,
	float* scaling, float* rotation, float* opacity_logit, const cudaStream_t stream)
{
	launch_graph::launchKernel(stream, createFromPcdCUDA, blocksFor(gaussian_count, kCreateFromPcdThreads),
		kCreateFromPcdThreads,
		0, colors, dist2, n, gaussian_count, min_dist2, opacity, inv_sh_c0, features_dc, sh_rest, scaling, rotation,
		opacity_logit);
}

void appendBboxFaces(const BboxFaceGaussians& gaussians, const float3 low, const float3 high, const int grid,
	const float opacity, const cudaStream_t stream)
{
	launch_graph::launchKernel(stream, appendBboxFacesCUDA,
		blocksFor(gaussians.end - gaussians.start, kAppendBboxThreads),
		kAppendBboxThreads, 0, gaussians, low, high, grid, opacity);
}

void loadEventKernels(const DensityEventKinds& events)
{
	constexpr const char* kLoad = "storage kernel load";
	if (events.movesGaussians())
		loadKernels(kLoad, gatherGaussiansCUDA<false>, zeroTensorsCUDA);
	if (events.gathers_adam_states)
		loadKernels(kLoad, gatherGaussiansCUDA<true>, gatherGaussianAdamStatesCUDA);
	if (events.anyLongAxis())
		loadKernels(kLoad, encodeMomentResetIndicesCUDA);
	if (events.anyStructure())
		loadKernels(kLoad, updateOpacityAndZeroMomentsCUDA<true>);
	if (events.opacity_decay)
		loadKernels(kLoad, updateOpacityAndZeroMomentsCUDA<false>);
	if (events.anyStructure() || events.anyLongAxis())
	{
		loadKernels(kLoad, copyStorageRangeCUDA);
		if (events.probes)
			loadKernels(kLoad, compactProbeTensorsCUDA, assignProbeSlotsCUDA);
	}
}

constexpr int kAccessorThreads = 256;

__global__ void __launch_bounds__(kAccessorThreads) packFeaturesCUDA(
    const float* sh, signed char* packed, int count, int coefficients)
{
    const int64_t t = linearThreadIndex64();
    const int lane = threadIdx.x & 31;
    const int coefficient = (t / 32) % coefficients;
    const int64_t first = t / (32 * coefficients) * 32;
    if (first >= count) return;
    const int idx = int(first) + lane;
    const bool live = idx < count;
    signed char rgb[3];
    const unsigned word = quantizeShCoefficient<false,kGatherStreamShRest>(
        [&](int k) { return live ? sh[3*(int64_t(idx)*coefficients + coefficient)+k] : 0.f; },
        live, lane == 0, 0, coefficient, idx, rgb);
    if (live) {
        auto* row = shRestRow(packed, coefficient, first);
        reinterpret_cast<unsigned short*>(row)[lane] = packShRedGreen(rgb[0],rgb[1]);
        row[kShBlueOffset+lane] = rgb[2];
    }
    if (lane == 0)
        reinterpret_cast<unsigned*>(recordRow<kShRestRows>(packed,kShRestValues,first))[coefficient] = word;
}

void packFeatures(const float* sh, int8_t* packed, int count, int coefficients, cudaStream_t stream)
{
    if (!coefficients) return;
    const int64_t size = wholeExponentBlocks(int64_t(count)) * coefficients;
    launch_graph::launchKernel(stream, packFeaturesCUDA, blocksFor(size,kAccessorThreads), kAccessorThreads,
        0, sh, packed, count, coefficients);
}

__global__ void __launch_bounds__(kAccessorThreads) readFeaturesCUDA(
	const int8_t* sh_rest, const vec3* dc, int64_t gaussian_count, float* out, int width)
{
	const int64_t i = linearThreadIndex64();
	if (i >= gaussian_count * width) return;
	const auto gaussian = i / width;
	const int c = i % width - int(dc != nullptr);
	const vec3 rgb = c < 0 ? dc[gaussian] : ShRestReader(sh_rest, int(gaussian))[c];
	out[3*i] = rgb.x;
	out[3*i+1] = rgb.y;
	out[3*i+2] = rgb.z;
}

void readFeatures(const int8_t* sh_rest, const float* dc, int64_t gaussian_count, float* out,
                  cudaStream_t stream, int coefficients)
{
	const int width = coefficients + int(dc != nullptr);
	const auto count = gaussian_count * width;
	if (!count) return;
	launch_graph::launchKernel(stream, readFeaturesCUDA, blocksFor(count, kAccessorThreads), kAccessorThreads, 0,
		sh_rest, reinterpret_cast<const vec3*>(dc), gaussian_count, out, width);
}

// The 3DGS get_covariance accessor: exact normalization and exp, not the raster path's approximate quaternion.cuh.
__global__ void __launch_bounds__(kAccessorThreads) readCovarianceCUDA(
	const float* scales, const float* rotation, float modifier, int64_t gaussian_count, float* out)
{
	const int64_t i = linearThreadIndex64();
	if (i >= gaussian_count) return;
	const float* q = rotation + 4*i;
	const float norm = sqrtf(q[0]*q[0] + q[1]*q[1] + q[2]*q[2] + q[3]*q[3]);
	const float w = q[0]/norm, x = q[1]/norm, y = q[2]/norm, z = q[3]/norm;
	float a[3][3] = {{1-2*(y*y+z*z), 2*(x*y-w*z), 2*(x*z+w*y)},
					 {2*(x*y+w*z), 1-2*(x*x+z*z), 2*(y*z-w*x)},
					 {2*(x*z-w*y), 2*(y*z+w*x), 1-2*(x*x+y*y)}};
	#pragma unroll
	for (int col = 0; col < 3; ++col) {
		const float s = modifier * expf(scales[3*i+col]);
		#pragma unroll
		for (int row = 0; row < 3; ++row)
			a[row][col] *= s;
	}
	int k = 0;
	#pragma unroll
	for (int r = 0; r < 3; ++r)
		for (int c = r; c < 3; ++c)
			out[6*i + k++] = a[r][0]*a[c][0] + a[r][1]*a[c][1] + a[r][2]*a[c][2];
}

void readCovariance(const float* scales, const float* rotation, float modifier, int64_t gaussian_count,
					float* out, cudaStream_t stream)
{
	launch_graph::launchKernel(stream, readCovarianceCUDA, blocksFor(gaussian_count, kAccessorThreads),
		kAccessorThreads, 0,
		scales, rotation, modifier, gaussian_count, out);
}
}
