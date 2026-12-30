#include "NativeBuffer.h"
// Modified for Spirula Studio: native CUDA storage and execution.
#include <cuda.h>
#include <cuda_runtime_api.h>
#include <dlfcn.h>
#include <cstdint>
#include <initializer_list>
#include <memory>
#include <utility>
#include <vector>

#include "common/cuda.h"
#include "common/launch_graph.h"
#include "rasterizer/rasterizer.h"
#include "rasterizer/buffers.h"
#include "tensors.h"
#include "scene.h"
#include "training/execution.h"
#include "training/optimizer.h"


namespace
{
constexpr double kScratchHeadroom = 0.0625;

template <typename Entry>
Entry driverEntry(const char* name)
{
	static void* const driver = dlopen("libcuda.so.1", RTLD_NOW);
	void* const entry = driver ? dlsym(driver, name) : nullptr;
	SS_IGS_CHECK(entry != nullptr, name, ": ", dlerror());
	return reinterpret_cast<Entry>(entry);
}
#define DRIVER(name) driverEntry<decltype(&name)>(#name)

const char* driverErrorString(const CUresult result)
{
	const char* text = "unknown error";
	DRIVER(cuGetErrorString)(result, &text);
	return text;
}

void driverCheck(const CUresult result, const char* operation)
{
	SS_IGS_CHECK(result == CUDA_SUCCESS, operation, ": ", driverErrorString(result));
}

struct DeviceRange
{
	struct Handle { size_t bytes; CUmemGenericAllocationHandle handle; };
	CUdeviceptr base = 0;
	size_t reserved = 0, mapped = 0, granularity = 0;
	CUmemAllocationProp prop = {};
	std::vector<Handle> handles;
	decltype(&cuMemUnmap) unmap = DRIVER(cuMemUnmap);
	decltype(&cuMemRelease) release = DRIVER(cuMemRelease);
	decltype(&cuMemAddressFree) address_free = DRIVER(cuMemAddressFree);
};
std::atomic<size_t> g_device_range_bytes{0};

DeviceRange* reserveDeviceRange(const int device)
{
	auto range = std::make_unique<DeviceRange>();
	range->prop.type = CU_MEM_ALLOCATION_TYPE_PINNED;
	range->prop.location = {CU_MEM_LOCATION_TYPE_DEVICE, device};
	static const auto granularity = DRIVER(cuMemGetAllocationGranularity);
	driverCheck(granularity(&range->granularity, &range->prop, CU_MEM_ALLOC_GRANULARITY_MINIMUM),
		"cuMemGetAllocationGranularity");
	size_t free_bytes = 0, total_bytes = 0;
	SS_IGS_CUDA(cudaMemGetInfo(&free_bytes, &total_bytes));
	range->reserved = (total_bytes + range->granularity - 1) / range->granularity * range->granularity;
	static const auto reserve = DRIVER(cuMemAddressReserve);
	driverCheck(reserve(&range->base, range->reserved, 0, 0, 0), "cuMemAddressReserve");
	return range.release();
}

void mapDeviceRange(DeviceRange& range, const size_t bytes, const char* field)
{
	if (bytes <= range.mapped)
		return;
	const size_t handle_bytes = (bytes - range.mapped + range.granularity - 1) / range.granularity * range.granularity;
	SS_IGS_CHECK(range.mapped + handle_bytes <= range.reserved, "state buffer ", field, " must be at most ",
		range.reserved, " bytes, got ", bytes);
	static const auto create = DRIVER(cuMemCreate);
	static const auto map = DRIVER(cuMemMap);
	static const auto set_access = DRIVER(cuMemSetAccess);
	if (range.handles.size() == range.handles.capacity())
		range.handles.reserve(2 * range.handles.size() + 1);
	CUmemGenericAllocationHandle handle = 0;
	CUresult created = create(&handle, handle_bytes, &range.prop, 0);
	if (created == CUDA_ERROR_OUT_OF_MEMORY)
	{
		igs::trimPool();
		created = create(&handle, handle_bytes, &range.prop, 0);
	}
	SS_IGS_CHECK(created == CUDA_SUCCESS, "cuMemCreate of ", handle_bytes, " bytes for state buffer ", field, ": ",
		driverErrorString(created));
	const CUdeviceptr at = range.base + range.mapped;
	const CUresult mapped = map(at, handle_bytes, 0, handle, 0);
	if (mapped != CUDA_SUCCESS)
	{
		range.release(handle);
		driverCheck(mapped, "cuMemMap");
	}
	const CUmemAccessDesc access = {range.prop.location, CU_MEM_ACCESS_FLAGS_PROT_READWRITE};
	const CUresult accessible = set_access(at, handle_bytes, &access, 1);
	if (accessible != CUDA_SUCCESS)
	{
		range.unmap(at, handle_bytes);
		range.release(handle);
		driverCheck(accessible, "cuMemSetAccess");
	}
	range.handles.push_back({handle_bytes, handle});
	range.mapped += handle_bytes;
	g_device_range_bytes += handle_bytes;
}

void releaseDeviceRange(void* context) noexcept
{
	DeviceRange* const range = static_cast<DeviceRange*>(context);
	cudaDeviceSynchronize();
	CUdeviceptr at = range->base;
	for (const DeviceRange::Handle& handle : range->handles)
	{
		range->unmap(at, handle.bytes);
		range->release(handle.handle);
		at += handle.bytes;
	}
	range->address_free(range->base, range->reserved);
	g_device_range_bytes -= range->mapped;
	delete range;
}

void growInPlace(igs::Tensor& t, const size_t n, const char* field)
{
	auto* range = static_cast<DeviceRange*>(t.context());
	if (!range) {
		range = reserveDeviceRange(t.get_device());
		t.adopt(reinterpret_cast<void*>(range->base), range, releaseDeviceRange);
	}
	mapDeviceRange(*range, n * t.element_size(), field);
	t.resizeMapped(n);
}

void ensureScratch(igs::Tensor& t, size_t N, const char* field)
{
	if ((size_t)t.numel() < N)
		growInPlace(t, N + (size_t)((double)N * kScratchHeadroom), field);
}

CudaRasterizer::Rasterizer::ResizeBuffer resizeFunctional(igs::Tensor& t, const char* field)
{
	return [&t, field](size_t N) {
		ensureScratch(t, N, field);
		return reinterpret_cast<char*>(t.data_ptr());
	};
}

igs::Tensor bufferPrefix(igs::Tensor& t, const int64_t n, const char* field)
{
	ensureScratch(t, (size_t)n, field);
	return t.narrow(0, 0, n);
}

void recordProjectedGradClear(launch_graph::List* list, int B, int P, const unsigned int* visibility_filter_bits,
	float* projected_grads, float* absolute, const AdamBinding& bound, Optimizer& optimizer, cudaStream_t stream, ProjectionRows rows)
{
	float2* const dL_dmeans2D_abs = reinterpret_cast<float2*>(absolute);
	int* const entropy_counts = bound.entropy_counts;
	int* const entropy_reset =
		entropy_counts != nullptr ? optimizer.entropyCountsSlot(1 - bound.entropy_slot) : nullptr;
	CudaRasterizer::clearProjectedGrads(B, P, visibility_filter_bits, projected_grads, dL_dmeans2D_abs, entropy_counts,
		entropy_reset,
		bound.entropy_reciprocals, stream, list, rows);
	if (entropy_reset != nullptr)
		optimizer.entropy_last_slot = bound.entropy_slot;
}
}

void ReserveStateBufferCUDA(igs::Tensor& buffer, const int64_t n, const char* field)
{
	if (buffer.numel() < n)
		growInPlace(buffer, (size_t)n, field);
}

int64_t StateBufferBytesCUDA()
{
	return (int64_t)g_device_range_bytes;
}

namespace
{

const STORAGE::ShRestValue* shRestPtr(const igs::Tensor& tensor)
{
	return tensor.numel() == 0 ? nullptr : static_cast<const STORAGE::ShRestValue*>(tensor.data_ptr());
}

CameraImageIndices cameraImageIndices(const std::vector<int64_t>& image_indices)
{
	CameraImageIndices indices{};
	for (size_t v = 0; v < image_indices.size(); ++v)
		indices.index[v] = (int)image_indices[v];
	return indices;
}

CudaRasterizer::Rasterizer::ResizeBuffers forwardBuffers(igs::Tensor& geom, igs::Tensor& binning,
	igs::Tensor& image, igs::Tensor& sample)
{
	if (binning.numel() == 0)
		CudaRasterizer::invalidateBinningCounterReuse();
	return {resizeFunctional(geom, "geometry"), resizeFunctional(binning, "binning"),
		resizeFunctional(image, "image"), resizeFunctional(sample, "samples")};
}

CudaRasterizer::Rasterizer::GaussianInputs gaussianInputs(int points, int degree, const igs::Tensor& means3D,
	const igs::Tensor& dc, const igs::Tensor& sh_rest, const igs::Tensor& opacity,
	const igs::Tensor& scales, const igs::Tensor& rotations, float compact_box_mult)
{
	return {points, degree, means3D.data_ptr<STORAGE::Parameter>(),
		dc.data_ptr<STORAGE::Parameter>(),
		shRestPtr(sh_rest), opacity.data_ptr<STORAGE::Parameter>(), scales.data_ptr<STORAGE::Parameter>(),
		rotations.data_ptr<STORAGE::Parameter>(), compact_box_mult};
}

CudaRasterizer::Rasterizer::TileOrder tileOrder(const std::vector<igs::Tensor>& tile_caches,
	const TileCacheStates& tile_cache_states, const int64_t tiles_per_camera, const bool replay)
{
	CudaRasterizer::Rasterizer::TileOrder order{};
	for (size_t cam = 0; cam < tile_caches.size(); ++cam)
	{
		const igs::Tensor& cache = tile_caches[cam];
		const int64_t saved = tile_cache_states.entries[cam];
		const int64_t encoded_order = replay && tileOrderKind(saved) != kTileOrderReady ? tileOrderSlot(saved) : saved;
		const int64_t kind = tileOrderKind(encoded_order);
		uint32_t* const slots = reinterpret_cast<uint32_t*>(cache.data_ptr<int>());
		uint32_t* const current = slots + tileOrderSlot(encoded_order) * tiles_per_camera;
		order.target[cam] = slots + tileOrderTargetSlot(encoded_order) * tiles_per_camera;
		order.cache[cam] = kind == kTileOrderNone ? order.target[cam] : current;
		order.ready[cam] = kind == kTileOrderReady;
		order.stale[cam] = kind == kTileOrderStale;
	}
	return order;
}

}

TrainingForwardResult trainingForward(Execution& execution, TrainingCall& call, const bool replay)
{
	TrainingSceneArgs& s = *call.scene;
	const TrainingDrawArgs& d = *call.draw;
	launchPendingIteration(execution);
	const int B = static_cast<int>(d.tan_fovx.size());
	const int P = s.means3D.size(0);
	const int H = d.image_height;
	const int W = d.image_width;
	const CameraImageIndices image_indices = cameraImageIndices(d.image_indices);
	const auto records = s.rows.size(B*P);
	const int64_t grad_words = projected_grads::opacityOffset(1, records) + P;

	const igs::Tensor& out_color = d.color_buffer;
	igs::Tensor cov2D_depth;
	if (d.freq_statistics)
		cov2D_depth = bufferPrefix(s.cov2D_depth_buffer, (int64_t)records * kCov2DDepthFloats, "covariance and depth")
			.view({1, records, kCov2DDepthFloats});

	using CudaRasterizer::Rasterizer;
	const auto buffers = forwardBuffers(s.geomBuffer, s.binningBuffer, s.imgBuffer, s.sampleBuffer);

	const auto order = tileOrder(d.tile_caches, call.tile_cache_states, horizontalTiles(W) * verticalTiles(H), replay);
	const Rasterizer::Cameras cams = {
		B, d.viewmatrix.data_ptr<float>(), d.campos.data_ptr<float>(), d.tan_fovx.data(), d.tan_fovy.data(),
		image_indices, execution.depth_scale, d.centres.data(), d.fisheye.empty() ? nullptr : d.fisheye.data()};
	auto scene = gaussianInputs(P, d.degree, s.means3D, s.dc, s.sh_rest, s.opacity,
		s.scales, s.rotations, s.compact_box_mult);
	const Rasterizer::ImageSettings image{W, H, s.background.data_ptr<float>(), d.rays.rgb ? &d.rays : nullptr};
	scene.rows = s.rows;
	const auto result = Rasterizer::forward(
		buffers, cams, scene, image, reinterpret_cast<__half*>(out_color.data_ptr()),
		d.freq_statistics ? cov2D_depth.data_ptr<float>() : nullptr, order, call.sequence,
		s.means3D.get_device(), cudaStreamDefaultPtr(), execution.list);
	igs::Tensor projected_grads;
	if (s.rows.slots) {
		// After sorting only the 32-bit point list survives into backward.
		using namespace CudaRasterizer;
		const auto base = reinterpret_cast<std::uintptr_t>(s.binningBuffer.data_ptr());
		auto cursor = base;
		const auto bin = BinningState::fromChunk(cursor, result.sort_capacity);
		const auto end = reinterpret_cast<std::uintptr_t>(bin.point_list + result.sort_capacity) - base;
		const auto offset = (end + kChunkAlign - 1) & ~(kChunkAlign - 1);
		ensureScratch(s.binningBuffer, offset + grad_words * sizeof(float), "binning and gradients");
		projected_grads = s.binningBuffer.narrow(0, offset, grad_words * sizeof(float)).view(igs::kFloat);
		invalidateSortLookbackReuse();
	} else {
		projected_grads = bufferPrefix(s.projectedGradBuffer, grad_words, "projected gradients");
	}
	auto& chain = execution.list;
	const bool early_clear = !s.rows.slots && !replay && call.bind.entropy_weight == 0.0 &&
		result.projection_record >= 0 && !chain.empty() && chain.count < launch_graph::kMaxRecords;
	if (early_clear) {
		const int first = chain.count;
		auto* grads = projected_grads.data_ptr<float>();
		const auto* mask = CudaRasterizer::geometryVisibilityWords(s.geomBuffer.data_ptr<char>(), (size_t)B * P);
		float2* absolute = d.abs_grad ? reinterpret_cast<float2*>(grads + projected_grads::absOffset(1, s.rows.size(B*P))) : nullptr;
		CudaRasterizer::clearProjectedGrads(B, P, mask, grads, absolute, nullptr, nullptr, nullptr,
			cudaStreamDefaultPtr(), &chain, s.rows);
		chain.setDependencies(first, launch_graph::recordBit(result.projection_record));
		chain.markBackground(first);
	}
	if (execution.list.count > 0)
		markForwardPending(execution, B, {&s.background, &s.means3D, &s.opacity, &s.scales, &s.rotations, &d.viewmatrix,
			&d.campos, &s.dc, &s.sh_rest, &out_color, &cov2D_depth, &s.geomBuffer, &s.binningBuffer, &s.imgBuffer,
			&s.sampleBuffer, &projected_grads}, d.tile_caches);
	return {{s, d, image_indices, std::move(cov2D_depth), result.sort_capacity, result.bucket_word, result.pair_slot,
		result.render_record, early_clear}, std::move(projected_grads)};
}

namespace
{
void joinBackwardGraph(launch_graph::List& chain, const int render_record, const int clear_record, const int clear_end)
{
	const bool clear_beside_loss = clear_record >= 2;
	if (clear_beside_loss)
	{
		chain.setDependencies(clear_record, launch_graph::recordBit(render_record));
		for (int k = clear_record; k < clear_end; ++k)
			chain.markBackground(k);
		chain.recs[clear_end].deps = 0u;
	}
	joinAfter(chain, clear_record);
	if (clear_beside_loss)
		chain.recs[clear_end].deps |= launch_graph::recordBit(clear_end - 1);
}
}

TrainingForwardStatistics geometryStatistics(const igs::Tensor& geomBuffer, const igs::Tensor& cov2D_depth, int B, int P)
{
	char* const base = reinterpret_cast<char*>(geomBuffer.data_ptr());
	const auto geom = CudaRasterizer::geometryStatisticsView(base, (size_t)B * P);
	const auto plane = [&](const void* p, const int64_t bytes) {
		return geomBuffer.narrow(0, reinterpret_cast<const char*>(p) - base, bytes);
	};
	const int64_t words = visibilityWords<int64_t>(P);
	const igs::Tensor means2D_conic_opacity = plane(geom.means2D_conic_opacity,
		cov2D_depth.numel() / kCov2DDepthFloats * sizeof(Mean2DConicOpacity)).view(igs::kFloat);
	const igs::Tensor visibility_filter_bits = plane(geom.visibility_filter_bits, B * words * 4)
		.view(igs::kInt).view({B, words});
	return {cov2D_depth, means2D_conic_opacity, visibility_filter_bits};
}

igs::Tensor projectedGradTensor(const igs::Tensor& projected_grads, int64_t views, int64_t points)
{
	constexpr int64_t width = projected_grads::kRecordFloats;
	return projected_grads.view(igs::kFloat).narrow(0, 0, (int64_t)views * points * width).view({views, points, width});
}

void backwardAndApplyAdam(Execution& execution, const ForwardContext& c, const igs::Tensor& projected_grad_tensor,
	const igs::Tensor& raster_gradient, Optimizer& optimizer)
{
	launch_graph::List& chain = execution.list;
	const TrainingSceneArgs& s = c.scene;
	const TrainingDrawArgs& d = c.draw;
	const CameraImageIndices& image_indices = c.image_indices;
	const int B = static_cast<int>(d.tan_fovx.size());
	const int P = (int)s.means3D.size(0);
	const int H = d.image_height;
	const int W = d.image_width;

	const bool joined = !s.rows.slots && !c.projected_cleared && backwardJoinsPendingForward(execution, B);
	if (!joined)
	{
		launchPendingIteration(execution);
		launchRemainingLoss(execution);
	}

	float* const projected_grads = projected_grad_tensor.data_ptr<float>();
	float* const dL_dmeans2D_abs = d.abs_grad ? projected_grads + projected_grads::absOffset(1, s.rows.size(B*P)) : nullptr;
	float* const dL_dopacity = projected_grads + projected_grads::opacityOffset(1, s.rows.size(B*P));

	const auto geometry = CudaRasterizer::geometryStatisticsView(s.geomBuffer.data_ptr<char>(), (size_t)B * P);
	const unsigned int* const visibility_filter_bits = geometry.visibility_filter_bits;
	optimizer.step.projections = geometry.means2D_conic_opacity;
	const cudaStream_t stream = cudaStreamDefaultPtr();
	const int clear_record = chain.count;
	if (!c.projected_cleared)
		recordProjectedGradClear(&chain, B, P, visibility_filter_bits, projected_grads, dL_dmeans2D_abs,
			optimizer.binding, optimizer, stream, s.rows);
	const int clear_end = chain.count;
	if (d.rays.transmission && !d.rays.rgb) {
		SS_IGS_CHECK(!joined, "ray gradients require a submitted forward pass");
		renderRayChannels(c, projected_grads, reinterpret_cast<float2*>(dL_dmeans2D_abs), dL_dopacity, &chain);
	}

	const CudaRasterizer::Rasterizer::Cameras cams = {
		B, d.viewmatrix.data_ptr<float>(), d.campos.data_ptr<float>(), d.tan_fovx.data(), d.tan_fovy.data(),
		image_indices, 0, d.centres.data(), d.fisheye.empty() ? nullptr : d.fisheye.data()};
	using CudaRasterizer::Rasterizer;
	Rasterizer::GaussianInputs scene{};
	scene.P = P;
	scene.rows = s.rows;
	optimizer.step.rows = s.rows;
	scene.D = d.degree;
	scene.means3D = s.means3D.data_ptr<STORAGE::Parameter>();
	scene.sh_rest = shRestPtr(s.sh_rest);
	scene.scales = s.scales.data_ptr<STORAGE::Parameter>();
	scene.rotations = s.rotations.data_ptr<STORAGE::Parameter>();
	scene.opacities = s.opacity.data_ptr<float>();
	const Rasterizer::ImageSettings image{W, H, nullptr, d.rays.rgb ? &d.rays : nullptr, d.detail};
	const Rasterizer::StateBuffers<char*> buffers{
		reinterpret_cast<char*>(s.geomBuffer.data_ptr()), reinterpret_cast<char*>(s.binningBuffer.data_ptr()),
		reinterpret_cast<char*>(s.imgBuffer.data_ptr()), reinterpret_cast<char*>(s.sampleBuffer.data_ptr())};
	// Each word packs two vertically adjacent FP16 values. The single-camera view omits its camera axis.
	const uint32_t* const dL_dout_color = reinterpret_cast<const uint32_t*>(raster_gradient.data_ptr());
	Rasterizer::backward(cams, scene, image, c.sort_capacity, c.bucket_word, visibility_filter_bits, buffers,
		reinterpret_cast<const __half2*>(d.color_buffer.data_ptr()), dL_dout_color, projected_grads, dL_dmeans2D_abs,
		dL_dopacity,
		c.cov2D_depth.defined() ? c.cov2D_depth.data_ptr<float>() : nullptr, c.pair_slot,
		optimizer.sh, optimizer.step, execution.freq_transmittance_gate, s.means3D.get_device(), stream,
		&chain);
	if (joined)
		joinBackwardGraph(chain, c.render_record, clear_record, clear_end);
	// External losses submit forward first. Keep clear, ray gradients and Adam ordered.
	launchIteration(execution);
	if (!optimizer.step.partial) optimizer.consumeStep();
}

namespace instantgs {
template <FORWARD::Variant VARIANT>
igs::Tensor renderForward(const igs::Tensor& background, const GaussianParameters& parameters,
	const Camera& camera, const int degree, const float compact_box_mult,
	ForwardScratch& scratch, const igs::Tensor& color_buffer, const float depth_scale)
{
	const int image_height = camera.image_height, image_width = camera.image_width;
	const auto& [means3D, opacity, scales, rotations, dc, sh_rest] = parameters;

	auto* output = color_buffer.data_ptr();
	const auto color = background;
	const int P = means3D.size(0);
	if (P == 0)
	{
		CudaRasterizer::Rasterizer::fillBackground<VARIANT>(image_width, image_height, color.data_ptr<float>(), output,
			cudaStreamDefaultPtr());
		return color_buffer;
	}
	const auto xyz = means3D;
	const auto opacities = opacity;
	const auto scaling = scales;
	const auto rotation = rotations;
	auto& [geom, binning, image, sample] = scratch;
	const auto buffers = forwardBuffers(geom, binning, image, sample);
	const CudaRasterizer::Rasterizer::Cameras cams = {
		1, camera.world_view_transform.data_ptr<float>(), camera.camera_center.data_ptr<float>(),
		&camera.tanfovx, &camera.tanfovy, CameraImageIndices{}, depth_scale};
	const auto scene = gaussianInputs(P, degree, xyz, dc, sh_rest, opacities, scaling, rotation, compact_box_mult);
	const CudaRasterizer::Rasterizer::ImageSettings image_settings{image_width, image_height, color.data_ptr<float>()};
	CudaRasterizer::Rasterizer::forwardRender<VARIANT>(buffers, cams, scene, image_settings, output, xyz.get_device(),
		cudaStreamDefaultPtr());
	return color_buffer;
}

template RenderForward renderForward<FORWARD::Variant::kRender>;
template RenderForward renderForward<FORWARD::Variant::kRenderFP16>;
}
