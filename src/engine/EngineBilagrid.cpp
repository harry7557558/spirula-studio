// Engine bilagrid integration (RGB / depth / normal).
//
// Pool keys are scoped under "eng.bg.*" so the pool reports them as engine state.

#include "engine/Engine.h"
#include "backend/api/InstantImage.h"
#include "engine/EngineCommon.h"
#include "engine/EngineInternal.h"
#include "engine/EngineState.h"

#include "kernels/bilagrid/BilagridBindings.h"
#include "kernels/bilagrid/BilagridReader.cuh"
#include "kernels/bilagrid/BilagridBwdTiming.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <stdexcept>
#include <string>
#include <vector>
#include "core/Env.h"


static constexpr backend::Stream kBilagridStream = (backend::Stream)0;

// --- Bilagrid backward timing (Phase 2 of the backward-selection plan) -------
// Async per-dispatch GPU timer, harvested one iteration behind. In Phase 2 the
// harvested times are only logged (SS_BILAGRID_PROFILE=1); Phase 5 feeds
// them to the BilagridBwdSelector. Gated off by default -> zero overhead.
// Deliberately leaked, and never a plain static: its destructor hands query
// slots back to the Vulkan runtime, and by the time a static destructor runs
// the runtime is already gone -- the Context singleton is constructed on first
// use, so it is destroyed *before* anything constructed at load, and the
// runtime's global mutexes go with it. libc++ throws `mutex lock failed:
// Invalid argument` out of a destructor for that, aborting the process after a
// clean run; glibc happens to return success from the same call. Process exit
// reclaims the slots regardless, so there is nothing to free here.
static spirula::bilagrid::BwdTimingRing& g_bg_bwd_timer =
    *new spirula::bilagrid::BwdTimingRing();
static std::vector<spirula::bilagrid::BwdMeasurement> g_bg_bwd_meas;
// Per-type selectors; each family owns its arm table and its learned stats.
static spirula::bilagrid::BilagridBwdSelector
    g_bg_sel_affine(spirula::bilagrid::affine_arms());
static spirula::bilagrid::BilagridBwdSelector
    g_bg_sel_ppisp(spirula::bilagrid::ppisp_arms());
static spirula::bilagrid::BilagridBwdSelector
    g_bg_sel_loglinear(spirula::bilagrid::loglinear_arms());
static spirula::bilagrid::BilagridBwdSelector
    g_bg_sel_depth(spirula::bilagrid::depth_arms());
static spirula::bilagrid::BilagridBwdSelector
    g_bg_sel_normal(spirula::bilagrid::normal_arms());

// Selector for a bilagrid family id (0 affine, 1 ppisp, 2 loglinear, 3 depth,
// 4 normal), or nullptr if not selector-driven.
static spirula::bilagrid::BilagridBwdSelector* _bg_selector_for(int family) {
    switch (family) {
        case 0: return &g_bg_sel_affine;
        case 1: return &g_bg_sel_ppisp;
        case 2: return &g_bg_sel_loglinear;
        case 3: return &g_bg_sel_depth;
        case 4: return &g_bg_sel_normal;
        default: return nullptr;
    }
}

static bool _bg_bwd_profile() {
    static const bool on = spirula::env("BILAGRID_PROFILE") != nullptr;
    return on;
}

// The selector drives the PPISP RGB backward arm choice (v1@tile / v2). On by
// default; SS_BILAGRID_BWD=off restores the fixed-v1 baseline (no selector,
// timing only under the profile flag).
static bool _bg_selector_on() {
    static const bool on = []() {
        const char* e = spirula::env("BILAGRID_BWD");
        return !(e && std::string(e) == "off");
    }();
    return on;
}

// Record backward timings when the selector needs them (always, to keep it
// adapting) or when profiling. Off only in the pinned-baseline (off) case
// without profiling.
static bool _bg_bwd_timing_on() {
    return _bg_bwd_profile() || _bg_selector_on();
}

// Dump the selector's per-(resolution,arm) table at exit under the profile
// flag -- the money output for benchmarking which arm won where.
namespace {
struct BgSelectorDumper {
    ~BgSelectorDumper() {
        if (_bg_bwd_profile()) {
            g_bg_sel_affine.dump(stderr);
            g_bg_sel_ppisp.dump(stderr);
            g_bg_sel_loglinear.dump(stderr);
            g_bg_sel_depth.dump(stderr);
            g_bg_sel_normal.dump(stderr);
        }
    }
} g_bg_selector_dumper;
}  // namespace


// Validate optim_bits: 32 = off, 4 or 8 = enabled.
static void _validate_optim_bits(const char* fn, int bits) {
    if (bits != 32 && bits != 8 && bits != 4) {
        throw std::runtime_error(
            std::string(fn) + ": optim_bits must be 32 (off), 4, or 8; got " +
            std::to_string(bits));
    }
}
// Validate value_bits: 32 = off, 16 = enabled.
static void _validate_value_bits(const char* fn, int bits) {
    if (bits != 32 && bits != 16) {
        throw std::runtime_error(
            std::string(fn) + ": value_bits must be 32 (off) or 16; got " +
            std::to_string(bits));
    }
}

// The kernels address the table from a per-grid base built in 64 bits, then
// in 32 bits within a grid and within one step's gradient rows; a sweep of
// the whole table splits into dispatches of whole grids under 2^30 cells.
static constexpr int64_t kBilagridMaxGridCells = int64_t(1) << 22;
static constexpr int64_t kBilagridMaxGradCells = int64_t(1) << 30;

static void _validate_cell_count(const char* fn, int L, int H, int W, int C) {
    const int64_t cells = (int64_t)L * H * W * C;
    if (cells > kBilagridMaxGridCells) {
        throw std::runtime_error(
            std::string(fn) + ": one bilagrid grid of " + std::to_string(L) +
            "x" + std::to_string(H) + "x" + std::to_string(W) + "x" +
            std::to_string(C) + " = " + std::to_string(cells) +
            " cells exceeds " + std::to_string(kBilagridMaxGridCells) +
            ". Reduce bilagrid_shape.");
    }
}

// Allocate the 16-bit packed grid + per-256-cell float2 bounds for a bilagrid
// when value_bits == 16. The bound buffer is zeroed (mm = (0, 0) per block);
// the first Adam step's value-bound block-reduce installs real bounds.
template<typename BG>
static void _alloc_grids_quant(BG& bg, PoolSlot slot, int64_t cells) {
    constexpr int64_t BLOCK_SIZE = QuantizedTensor<16, 256>::kBlockSize;
    int64_t n_bounds = (cells + BLOCK_SIZE - 1) / BLOCK_SIZE;
    bg.grids_quant.resize(slot, cells, n_bounds);
    bg.grids_quant.zero();
}

// One-shot encode-then-free: encode the fp32 grids into the packed buffer +
// bounds, then drop the fp32 pool slot. Subsequent sampler / Adam calls read
// and write through `grids_quant` only. The DT5D's shape descriptor is kept
// (set_shape_no_alloc) so downstream size<>() queries still work.
template<typename BG>
static void _encode_and_free_fp32(BG& bg, PoolSlot fp32_pool_key) {
    int64_t N = bg.grids.template size<0>();
    int64_t L = bg.grids.template size<1>();
    int64_t H = bg.grids.template size<2>();
    int64_t W = bg.grids.template size<3>();
    int64_t C = bg.grids.template size<4>();
    int64_t total_cells = N * L * H * W * C;
    bilagrid_encode_q16_launch(
        bg.grids.data_ptr(),
        (uint16_t*)bg.grids_quant.packed_ptr(),
        bg.grids_quant.bounds_ptr(),
        total_cells,
        (backend::Stream)0);
    DevicePool::global().free(fp32_pool_key);
    bg.grids.set_shape_no_alloc(N, L, H, W, C);
}

// Construct a BilagridReader that dispatches on the bilagrid's value_bits.
template<typename BG>
static inline BilagridReader _bg_reader(const BG& bg) {
    if (bg.value_bits == 32) return BilagridReader(bg.grids.data_ptr());
    return BilagridReader::from_q16(
        (const uint16_t*)bg.grids_quant.packed_ptr(),
        bg.grids_quant.bounds_ptr());
}

void engine_init_bilagrid_rgb(int n_grids, std::string type, int L, int H, int W,
                              int optim_bits, int value_bits, bool use_adagrad) {
    _validate_optim_bits("engine_init_bilagrid_rgb", optim_bits);
    _validate_value_bits("engine_init_bilagrid_rgb", value_bits);
    int C;
    if (type == "affine") C = 12;
    else if (type == "ppisp" || type == "loglinear") C = 9;
    else throw std::runtime_error("engine_init_bilagrid_rgb: unknown type " + type);
    if (n_grids <= 0)
        throw std::runtime_error("engine_init_bilagrid_rgb: n_grids must be > 0");
    _validate_cell_count("engine_init_bilagrid_rgb", L, H, W, C);

    engine().instant_grid = {};
    engine().bilagrid_rgb.type = type;
    engine().bilagrid_rgb.C = C;
    engine().bilagrid_rgb.optim_bits = optim_bits;
    engine().bilagrid_rgb.value_bits = value_bits;
    engine().bilagrid_rgb.use_adagrad = use_adagrad;
    // fp32 grids is the working buffer regardless of value_bits during init
    // (identity-init and zero-init both need fp32 writes); when quantized we
    // encode it to packed below and then free the fp32 slot at first
    // optimizer step (handled in EngineLoss / EngineBilagrid bilagrid step).
    engine().bilagrid_rgb.grids.resize(PoolSlot::EngBgRgbGrids, n_grids, L, H, W, C);
    if (type == "affine") {
        engine().bilagrid_rgb.grids.zero();
        bilagrid_affine_identity_init(
            engine().bilagrid_rgb.grids.data_ptr(), n_grids, L, H, W, kBilagridStream);
    } else {
        engine().bilagrid_rgb.grids.zero();
    }
    if (value_bits == 16) {
        int64_t cells = (int64_t)n_grids * L * H * W * C;
        _alloc_grids_quant(engine().bilagrid_rgb, PoolSlot::EngBgRgbGridsQ, cells);
        _encode_and_free_fp32(engine().bilagrid_rgb, PoolSlot::EngBgRgbGrids);
    } else {
        engine().bilagrid_rgb.grids_quant = QuantizedTensor<16, 256>();
    }
    engine().bilagrid_rgb.enabled = true;
    engine().bilagrid_rgb.optim_initialized = false;
}

void engine_init_bilagrid_depth(int n_grids, int L, int H, int W,
                                int optim_bits, int value_bits, bool use_adagrad) {
    _validate_optim_bits("engine_init_bilagrid_depth", optim_bits);
    _validate_value_bits("engine_init_bilagrid_depth", value_bits);
    if (n_grids <= 0)
        throw std::runtime_error("engine_init_bilagrid_depth: n_grids must be > 0");
    _validate_cell_count("engine_init_bilagrid_depth", L, H, W, 2);
    engine().bilagrid_depth.optim_bits = optim_bits;
    engine().bilagrid_depth.value_bits = value_bits;
    engine().bilagrid_depth.use_adagrad = use_adagrad;
    engine().bilagrid_depth.grids.resize(PoolSlot::EngBgDepthGrids, n_grids, L, H, W, 2);
    engine().bilagrid_depth.grids.zero();
    engine().bilagrid_depth.scalars.resize(PoolSlot::EngBgDepthScalars, n_grids);
    engine().bilagrid_depth.scalars.zero();
    if (value_bits == 16) {
        int64_t cells = (int64_t)n_grids * L * H * W * 2;
        _alloc_grids_quant(engine().bilagrid_depth, PoolSlot::EngBgDepthGridsQ, cells);
        _encode_and_free_fp32(engine().bilagrid_depth, PoolSlot::EngBgDepthGrids);
    } else {
        engine().bilagrid_depth.grids_quant = QuantizedTensor<16, 256>();
    }
    engine().bilagrid_depth.enabled = true;
    engine().bilagrid_depth.optim_initialized = false;
}

void engine_init_bilagrid_normal(int n_grids, int L, int H, int W,
                                 int optim_bits, int value_bits, bool use_adagrad) {
    _validate_optim_bits("engine_init_bilagrid_normal", optim_bits);
    _validate_value_bits("engine_init_bilagrid_normal", value_bits);
    if (n_grids <= 0)
        throw std::runtime_error("engine_init_bilagrid_normal: n_grids must be > 0");
    _validate_cell_count("engine_init_bilagrid_normal", L, H, W, 3);
    engine().bilagrid_normal.optim_bits = optim_bits;
    engine().bilagrid_normal.value_bits = value_bits;
    engine().bilagrid_normal.use_adagrad = use_adagrad;
    engine().bilagrid_normal.grids.resize(PoolSlot::EngBgNormalGrids, n_grids, L, H, W, 3);
    engine().bilagrid_normal.grids.zero();
    if (value_bits == 16) {
        int64_t cells = (int64_t)n_grids * L * H * W * 3;
        _alloc_grids_quant(engine().bilagrid_normal, PoolSlot::EngBgNormalGridsQ, cells);
        _encode_and_free_fp32(engine().bilagrid_normal, PoolSlot::EngBgNormalGrids);
    } else {
        engine().bilagrid_normal.grids_quant = QuantizedTensor<16, 256>();
    }
    engine().bilagrid_normal.enabled = true;
    engine().bilagrid_normal.optim_initialized = false;
}

// Unseen cameras have only TV gradients. Bring them current before a sampler,
// a global readout or a checkpoint observes their parameters.
static void instant_grid_catch_up(const int* indices, int batch) {
#ifndef SS_BACKEND_VULKAN
    auto& w = engine().instant_grid;
    if (!w.steps) return;
    auto& bg = engine().bilagrid_rgb;
    const bool flush = batch == 0 || batch > 8;
    if (bg.value_bits == 16)
        spirula::instant_grid_compact((uint16_t*)bg.grids_quant.packed_ptr(), bg.grids_quant.bounds_ptr(),
            bg.adagrad_quant.packed_ptr(), bg.adagrad_quant.bounds_ptr(), nullptr, flush ? nullptr : indices,
            (int)bg.grids.size<0>(), flush ? 0 : batch, w.lr, w.tv, 1.f, w.applied.data_ptr(), w.steps, flush);
    else
        spirula::instant_grid_step(bg.grids.data_ptr(), bg.accum_f.data_ptr(), nullptr,
            flush ? nullptr : indices, (int)bg.grids.size<0>(), flush ? 0 : batch, w.lr, w.tv,
            1.f, w.applied.data_ptr(), w.steps, flush);
    if (flush) w.steps = 0;
#else
    (void)indices;
    (void)batch;
#endif
}

void _engine_instant_grid_flush() {
    instant_grid_catch_up(nullptr, 0);
}

// Compute TV losses for each enabled bilagrid into a pool-backed 3-float
// device buffer at [rgb_tv, depth_tv, normal_tv]; unset entries stay 0.
void _engine_bilagrid_tv_into(float* tv_buf3_device) {
    if (engine().instant) _engine_instant_grid_flush();
    StepTimingScope timing(
        engine().bilagrid_rgb.enabled ? StepPart::Appearance : StepPart::Geometry,
        StepScale::Images);
    backend::memset_async(tv_buf3_device, 0, 3 * sizeof(float), kBilagridStream);
    auto run = [&](auto& bg, int slot) {
        if (bg.grids.template size<0>() == 0) return;
        int N = (int)bg.grids.template size<0>();
        int L = (int)bg.grids.template size<1>();
        int H = (int)bg.grids.template size<2>();
        int W = (int)bg.grids.template size<3>();
        int C = (int)bg.grids.template size<4>();
        BilagridReader br = _bg_reader(bg);
        tv_loss_forward(br, tv_buf3_device + slot,
                        N, C, L, H, W, kBilagridStream);
    };
    if (engine().bilagrid_rgb.enabled) run(engine().bilagrid_rgb, 0);
    if (engine().bilagrid_depth.enabled) run(engine().bilagrid_depth, 1);
    if (engine().bilagrid_normal.enabled) run(engine().bilagrid_normal, 2);
}

void _set_cur_cam_indices(BufferView<1> cams) {
    auto& s = engine();
    s.optim.projective_one_center = false;
    s.optim.projective_center_id = -1;
    if (cams.data == nullptr || cams.shape[0] <= 0) {
        s.bilagrid_cur_cam_indices = DeviceVector<int32_t>();
        return;
    }
    s.bilagrid_cur_cam_indices = _hv_to_dv<int32_t>(PoolSlot::EngBgCamIndices,cams);
    // InstantGS never computes the Standard projective-depth step.
    if (s.instant && s.in_train_step) return;
    int64_t n = cams.shape[0];
    const auto& centers = s.projective_centers_host;
    if (centers.empty()) { s.optim.projective_one_center = n == 1; return; }
    const int32_t* indices = static_cast<const int32_t*>(cams.data);
    std::vector<int32_t> host;
    if (_is_device_ptr(indices)) {
        host.resize(n);
        backend::memcpy_sync(host.data(),indices,n*sizeof(int32_t),backend::MemcpyKind::DeviceToHost);
        indices = host.data();
    }
    int32_t first = indices[0];
    if (first < 0 || (size_t)first >= centers.size()) return;
    const float4 c = centers[first];
    for (int64_t i = 1; i < n; ++i) {
        int32_t id = indices[i];
        if (id < 0 || (size_t)id >= centers.size()) return;
        const float4 v = centers[id];
        if (c.x != v.x || c.y != v.y || c.z != v.z) return;
    }
    s.optim.projective_one_center = true;
    s.optim.projective_center_id = first;
}

// Apply bilagrid forward in-place for each enabled type for the current batch.
// Saves a pre-bilagrid copy used by the backward pass.
//
// The kernel uses indirect grid indexing: each image in the batch (index `ni`
// inside the kernel) reads from the grid slot `cam_indices[ni]`. This allows
// a multi-image batch with different per-image cam_idx values to be processed
// in a single kernel launch without any gather of grid params. When
// `cam_indices` is empty/null, kernels fall back to identity (ni -> ni).
void engine_bilagrid_forward(BufferView<1> cam_indices) {
    StepTimingScope timing(
        engine().bilagrid_rgb.enabled ? StepPart::Appearance : StepPart::Geometry,
        StepScale::Pixels);
    _set_cur_cam_indices(cam_indices);
    int H = engine().camera.height;
    int W = engine().camera.width;
    int C_batch = (int)engine().camera.num;
    if (C_batch <= 0) return;

    const int* cam_idx_dev = engine().bilagrid_cur_cam_indices.data_ptr();

    if (engine().instant) instant_grid_catch_up(cam_idx_dev, C_batch);

    // --- RGB: applies to engine().fwd.renders.rgb ---
    if (engine().bilagrid_rgb.enabled) {
        auto& fwd_rgb_tensor = std::get<0>(engine().fwd.renders);
        if (fwd_rgb_tensor.data_ptr() == nullptr)
            throw std::runtime_error("engine_bilagrid_forward: forward_3dgs must run first");

        // pre = current renders.rgb (pointer alias, no D2D copy). The bilagrid
        // kernels already accept distinct in/out pointers, so we read pre and
        // write into a fresh "post" buffer, then re-point engine state.
        auto& fwd = engine().fwd;
        engine().bilagrid_rgb.fwd_pre = fwd_rgb_tensor;
        engine().bilagrid_rgb.fwd_pre_fmt = fwd.rgb_fmt;
        engine().bilagrid_rgb.fwd_pre_transient =
            fwd_rgb_tensor.data_ptr() != nullptr &&
            fwd_rgb_tensor.data_ptr() == engine().appearance.transient_post.data_ptr();
        DeviceTensor3D<float3> post_rgb =
            _engine_image(PoolSlot::EngBgRgbPost, C_batch, H, W, fwd.image_fmt);
        const PixelPtr in_ptr(fwd_rgb_tensor.data_ptr(), fwd.rgb_fmt);
        const PixelOut out_ptr(post_rgb.data_ptr(), fwd.image_fmt);

        int L = (int)engine().bilagrid_rgb.grids.size<1>();
        int gH = (int)engine().bilagrid_rgb.grids.size<2>();
        int gW = (int)engine().bilagrid_rgb.grids.size<3>();
        // Pass the FULL grid table; kernel does the per-image indirect lookup.
        BilagridReader grid_ptr = _bg_reader(engine().bilagrid_rgb);

        if (engine().bilagrid_rgb.type == "affine") {
            bilagrid_uniform_sample_forward(
                grid_ptr, in_ptr, out_ptr,
                /*N=*/C_batch, L, gH, gW, H, W,
                kBilagridStream, cam_idx_dev);
        } else if (engine().bilagrid_rgb.type == "ppisp") {
            bilagrid_ppisp_uniform_sample_forward(
                grid_ptr, in_ptr, out_ptr,
                /*N=*/C_batch, L, gH, gW, H, W,
                kBilagridStream, cam_idx_dev);
        } else if (engine().bilagrid_rgb.type == "loglinear") {
            bilagrid_loglinear_uniform_sample_forward(
                grid_ptr, in_ptr, out_ptr,
                /*N=*/C_batch, L, gH, gW, H, W,
                kBilagridStream, cam_idx_dev);
        }
        fwd_rgb_tensor = post_rgb;
        fwd.rgb_fmt = fwd.image_fmt;
    }

    // --- Depth (gt side) ---
    if (engine().bilagrid_depth.enabled && engine().gt.depth.data_ptr() != nullptr) {
        // pre = current gt.depth (pointer alias). The bilagrid sample kernel
        // reads `pre` and writes a fresh "post" buffer; we re-point gt.depth
        // at the post so the loss reads the transformed depth and the bwd
        // hook still has the original gt via fwd_pre. The bilagrid acts on
        // the GT depth at GT's own (H, W), which may differ from render shape.
        engine().bilagrid_depth.fwd_pre = engine().gt.depth;
        int H_d = (int)engine().gt.depth.template size<1>();
        int W_d = (int)engine().gt.depth.template size<2>();
        DeviceTensor3D<float> post_depth;
        post_depth.resize(PoolSlot::EngBgDepthPost, C_batch, H_d, W_d);

        // One median per image over the pre-bilagrid depth, scattered into
        // the per-camera table: the uniform sampler reads scalars[cam], so a
        // batch-wide (`patched`) median would leave every slot but 0 unwritten.
        float* scalar_full = engine().bilagrid_depth.scalars.data_ptr();
        float* tmp_scalars = DevicePool::global().acquire<float>(
            PoolSlot::EngBgDepthTmpScalars, (size_t)C_batch);
        compute_depth_scalars(DeviceTensor3D<float>(engine().bilagrid_depth.fwd_pre.data_ptr(),
                                                    C_batch, H_d, W_d),
                              /*patched=*/false, DeviceVector<float>(tmp_scalars, C_batch));
        // Scatter tmp_scalars -> scalar_full at cam_indices.
        if (cam_idx_dev != nullptr) {
            bilagrid_scatter_floats(tmp_scalars, cam_idx_dev, C_batch,
                                    scalar_full, kBilagridStream);
        } else {
            // Identity: tmp_scalars[i] -> scalar_full[i].
            backend::memcpy_async(scalar_full, tmp_scalars,
                C_batch * sizeof(float), backend::MemcpyKind::DeviceToDevice, kBilagridStream);
        }

        int L = (int)engine().bilagrid_depth.grids.size<1>();
        int gH = (int)engine().bilagrid_depth.grids.size<2>();
        int gW = (int)engine().bilagrid_depth.grids.size<3>();
        BilagridReader grid_ptr = _bg_reader(engine().bilagrid_depth);
        bilagrid_depth_uniform_sample_forward(
            grid_ptr,
            (const float*)engine().bilagrid_depth.fwd_pre.data_ptr(),
            scalar_full,  // kernel reads scalars[cam_indices[ni]]
            post_depth.data_ptr(),
            /*N=*/C_batch, L, gH, gW, H_d, W_d,
            kBilagridStream, cam_idx_dev);
        engine().gt.depth = post_depth;
    }

    // --- Normal (gt side) ---
    if (engine().bilagrid_normal.enabled && engine().gt.normal.data_ptr() != nullptr) {
        // Same pointer-swap trick as depth: alias pre, write post, re-point gt.
        engine().bilagrid_normal.fwd_pre = engine().gt.normal;
        int H_n = (int)engine().gt.normal.template size<1>();
        int W_n = (int)engine().gt.normal.template size<2>();
        DeviceTensor3D<float3> post_normal;
        post_normal.resize(PoolSlot::EngBgNormalPost, C_batch, H_n, W_n);

        int L = (int)engine().bilagrid_normal.grids.size<1>();
        int gH = (int)engine().bilagrid_normal.grids.size<2>();
        int gW = (int)engine().bilagrid_normal.grids.size<3>();
        BilagridReader grid_ptr = _bg_reader(engine().bilagrid_normal);
        bilagrid_normal_uniform_sample_forward(
            grid_ptr,
            (const float*)engine().bilagrid_normal.fwd_pre.data_ptr(),
            (float*)post_normal.data_ptr(),
            /*N=*/C_batch, L, gH, gW, H_n, W_n,
            kBilagridStream, cam_idx_dev);
        engine().gt.normal = post_normal;
    }
}

// Bilagrid backward hook (Phase B): image-loss gradient now writes a
// SPARSE per-batch buffer (`eng.bg.*.image_grad` sized [C_batch, C, L, H, W])
// instead of the full N_grids-wide dense table. Reads of the bilagrid grid
// parameters still go through cam_indices for the true camera lookup. The
// per-batch buffer is zeroed up front so the kernel's atomicAdds start clean.
// The TV-loss contribution is no longer materialized here -- it folds into the
// fused optimizer step (BilagridFusedAdam.cu).
//
// For RGB the kernel additionally overwrites v_render_rgb (post-bilagrid ->
// pre-bilagrid) so it can flow into rasterization backward.
static void _ensure_bilagrid_batch_grad(
    DeviceTensor5D<float>& grad,
    const DeviceTensor5D<float>& grids,
    int C_batch,
    PoolSlot key
) {
    // grids may have data_ptr == nullptr when value_bits == 16 (canonical
    // store is the packed buffer); shape descriptor is still alive. Gate on
    // the SHAPE rather than data_ptr so the gradient buffer is still sized.
    if (grids.size<0>() == 0) return;
    int L = (int)grids.size<1>();
    int H = (int)grids.size<2>();
    int W = (int)grids.size<3>();
    int C = (int)grids.size<4>();
    if ((int64_t)C_batch * L * H * W * C > kBilagridMaxGradCells)
        throw std::runtime_error(
            "bilagrid: one step's " + std::to_string(C_batch) +
            " images need a gradient past " +
            std::to_string(kBilagridMaxGradCells) +
            " cells. Reduce the batch size or bilagrid_shape.");
    grad.resize(key, C_batch, L, H, W, C);
    grad.zero();
}

void _engine_bilagrid_step_rows(int64_t total) {
    auto& s = engine();
    auto& rows = s.bilagrid_rows;
    const bool any = s.bilagrid_rgb.enabled || s.bilagrid_depth.enabled ||
                     s.bilagrid_normal.enabled;
    rows.total = any ? (int)total : 0;
    rows.row = 0;
    rows.sized = 0;
    rows.cams.assign((size_t)rows.total, -1);
}

void _engine_bilagrid_pass_rows(int64_t row, BufferView<1> cam_indices) {
    auto& rows = engine().bilagrid_rows;
    if (rows.total == 0) return;
    const int64_t n = engine().camera.num;
    if (row < 0 || row + n > rows.total)
        throw std::runtime_error("bilagrid: a pass's cameras exceed the step's");
    rows.row = (int)row;
    const int32_t* idx = static_cast<const int32_t*>(cam_indices.data);
    const int64_t have = idx != nullptr ? cam_indices.shape[0] : 0;
    std::vector<int32_t> host;
    if (have > 0 && _is_device_ptr(idx)) {
        host.resize((size_t)have);
        backend::memcpy_sync(host.data(), idx, (size_t)have * sizeof(int32_t),
                             backend::MemcpyKind::DeviceToHost);
        idx = host.data();
    }
    // No table: the pass's image i reads grid i, as its forward does.
    for (int64_t i = 0; i < n; ++i)
        rows.cams[(size_t)(row + i)] = i < have ? idx[i] : (int32_t)i;
}

// Where this pass's backward writes: a buffer of its own, or -- in a step of
// several passes -- its rows of the step's, zeroed on the step's first use.
static float* _bilagrid_pass_grad(
    DeviceTensor5D<float>& grad,
    const DeviceTensor5D<float>& grids,
    int C_batch,
    PoolSlot key,
    int type
) {
    auto& rows = engine().bilagrid_rows;
    if (rows.total == 0) {
        _ensure_bilagrid_batch_grad(grad, grids, C_batch, key);
        return grad.data_ptr();
    }
    if (!(rows.sized >> type & 1u)) {
        _ensure_bilagrid_batch_grad(grad, grids, rows.total, key);
        rows.sized |= 1u << type;
    }
    if (grad.data_ptr() == nullptr) return nullptr;
    const int64_t per_camera = grids.size<1>() * grids.size<2>() *
                               grids.size<3>() * grids.size<4>();
    return grad.data_ptr() + (int64_t)rows.row * per_camera;
}

void _engine_bilagrid_backward_hook(
    const DeviceTensor3D<float3>& v_render_rgb,  // overwritten when RGB enabled
    const DeviceTensor3D<float>& v_ref_depth,    // input only
    const DeviceTensor3D<float3>& v_ref_normal   // input only
) {
    int H = engine().camera.height;
    int W = engine().camera.width;
    int C_batch = (int)engine().camera.num;
    const int* cam_idx_dev = engine().bilagrid_cur_cam_indices.data_ptr();

    // Use the previous iteration's timings before choosing again.
    const bool bg_timing = _bg_bwd_timing_on();
    if (bg_timing) {
        using namespace spirula::bilagrid;
        g_bg_bwd_meas.clear();
        g_bg_bwd_timer.harvest(g_bg_bwd_meas);
        for (const BwdMeasurement& m : g_bg_bwd_meas) {
            // Feed the family's selector (arm >= 0 == selector-driven dispatch).
            if (m.arm >= 0) {
                auto* sel = _bg_selector_for(m.key.family);
                if (sel) sel->update(m.key, m.arm, m.ms);
            }
            if (_bg_bwd_profile()) {
                std::fprintf(stderr,
                    "[bilagrid-bwd] family=%-9s res=%dx%d grid=%dx%dx%d "
                    "arm=%d gpu=%.3f ms\n",
                    family_name(m.key.family), m.key.W, m.key.H,
                    m.key.L, m.key.gH, m.key.gW, m.arm, m.ms);
            }
        }
    }

    // --- RGB backward ---
    if (engine().bilagrid_rgb.enabled && v_render_rgb.data_ptr() != nullptr &&
        engine().bilagrid_rgb.fwd_pre.data_ptr() != nullptr)
    {
        int L = (int)engine().bilagrid_rgb.grids.size<1>();
        int gH = (int)engine().bilagrid_rgb.grids.size<2>();
        int gW = (int)engine().bilagrid_rgb.grids.size<3>();
        BilagridReader grid_ptr = _bg_reader(engine().bilagrid_rgb);
        float* grad_grid_ptr = _bilagrid_pass_grad(
            engine().bilagrid_rgb.image_grad, engine().bilagrid_rgb.grids,
            C_batch, PoolSlot::EngBgRgbImageGrad, 0);

        // v_render_rgb is the gradient w.r.t. POST-bilagrid rgb (what entered loss).
        // The backward overwrites it with the gradient w.r.t. PRE-bilagrid rgb.
        float* v_rgb_ptr = (float*)v_render_rgb.data_ptr();
        if (engine().bilagrid_rgb.fwd_pre_transient) {
            pool_begin_phase(PoolPhase::ImageBwd);
            engine().bilagrid_rgb.fwd_pre = _engine_appearance_replay();
            engine().bilagrid_rgb.fwd_pre_transient = false;
        }
        const PixelPtr rgb_pre_ptr(engine().bilagrid_rgb.fwd_pre.data_ptr(),
                                   engine().bilagrid_rgb.fwd_pre_fmt);

        const std::string& bg_type = engine().bilagrid_rgb.type;
        spirula::bilagrid::ContextKey bg_key_rgb{
            spirula::bilagrid::family_id(bg_type), H, W, L, gH, gW};

        int bg_fam = spirula::bilagrid::family_id(bg_type);
        spirula::bilagrid::BilagridBwdSelector* bg_sel =
            _bg_selector_on() ? _bg_selector_for(bg_fam) : nullptr;
        const bool rgb_timed = bg_timing &&
            g_bg_bwd_timer.prepare(spirula::bilagrid::BWD_RGB);
        const bool scatter = engine().instant && bg_type == "ppisp" && L == 8 &&
            rgb_pre_ptr.f == PixelFormat::F32 && H >= 2*gH && W >= 2*gW &&
            !(bg_sel && bg_sel->pinned());
        int bg_arm = !scatter && bg_sel && (rgb_timed || bg_sel->pinned())
            ? bg_sel->sample(bg_key_rgb) : -1;

        if (rgb_timed)
            g_bg_bwd_timer.begin(spirula::bilagrid::BWD_RGB, bg_key_rgb, bg_arm,
                                 kBilagridStream);

        if (scatter) {
            bilagrid_ppisp_uniform_sample_backward_v2(
                grid_ptr, rgb_pre_ptr, v_rgb_ptr, grad_grid_ptr, v_rgb_ptr,
                C_batch, L, gH, gW, H, W, kBilagridStream, cam_idx_dev);
        } else if (bg_arm >= 0) {
            const spirula::bilagrid::BwdArm& a = bg_sel->arms()[bg_arm];
            bool use_v2 = a.impl == spirula::bilagrid::BwdImpl::V2Scatter;
            if (bg_type == "ppisp") {
                if (use_v2)
                    bilagrid_ppisp_uniform_sample_backward_v2(
                        grid_ptr, rgb_pre_ptr, v_rgb_ptr, grad_grid_ptr,
                        v_rgb_ptr, C_batch, L, gH, gW, H, W, kBilagridStream,
                        cam_idx_dev);
                else
                    bilagrid_ppisp_uniform_sample_backward_v1(
                        grid_ptr, rgb_pre_ptr, v_rgb_ptr, grad_grid_ptr,
                        v_rgb_ptr, C_batch, L, gH, gW, H, W, a.target_tile_size,
                        kBilagridStream, cam_idx_dev);
            } else if (bg_type == "affine") {
                if (use_v2)
                    bilagrid_uniform_sample_backward_v2(
                        grid_ptr, rgb_pre_ptr, v_rgb_ptr, grad_grid_ptr,
                        v_rgb_ptr, C_batch, L, gH, gW, H, W, kBilagridStream,
                        cam_idx_dev);
                else
                    bilagrid_uniform_sample_backward_v1(
                        grid_ptr, rgb_pre_ptr, v_rgb_ptr, grad_grid_ptr,
                        v_rgb_ptr, C_batch, L, gH, gW, H, W, a.target_tile_size,
                        kBilagridStream, cam_idx_dev);
            } else {  // loglinear
                if (use_v2)
                    bilagrid_loglinear_uniform_sample_backward_v2(
                        grid_ptr, rgb_pre_ptr, v_rgb_ptr, grad_grid_ptr,
                        v_rgb_ptr, C_batch, L, gH, gW, H, W, kBilagridStream,
                        cam_idx_dev);
                else
                    bilagrid_loglinear_uniform_sample_backward_v1(
                        grid_ptr, rgb_pre_ptr, v_rgb_ptr, grad_grid_ptr,
                        v_rgb_ptr, C_batch, L, gH, gW, H, W, a.target_tile_size,
                        kBilagridStream, cam_idx_dev);
            }
        } else if (bg_type == "affine") {  // selector off -> baseline v1@5
            bilagrid_uniform_sample_backward_v1(
                grid_ptr, rgb_pre_ptr, v_rgb_ptr,
                grad_grid_ptr, v_rgb_ptr,
                /*N=*/C_batch, L, gH, gW, H, W,
                /*target_tile_size=*/5,
                kBilagridStream, cam_idx_dev);
        } else if (bg_type == "ppisp") {  // selector off -> baseline v1@5
            bilagrid_ppisp_uniform_sample_backward_v1(
                grid_ptr, rgb_pre_ptr, v_rgb_ptr,
                grad_grid_ptr, v_rgb_ptr,
                /*N=*/C_batch, L, gH, gW, H, W,
                5, kBilagridStream, cam_idx_dev);
        } else if (bg_type == "loglinear") {
            bilagrid_loglinear_uniform_sample_backward_v1(
                grid_ptr, rgb_pre_ptr, v_rgb_ptr,
                grad_grid_ptr, v_rgb_ptr,
                /*N=*/C_batch, L, gH, gW, H, W,
                5, kBilagridStream, cam_idx_dev);
        }
        if (rgb_timed)
            g_bg_bwd_timer.end(spirula::bilagrid::BWD_RGB, kBilagridStream);
    }

    // --- Depth backward (accumulate into bilagrid grad; discard input grad) ---
    // We pass v_depth=nullptr so the bilagrid backward skips the kernel that
    // would compute the ∂L/∂pre-bilagrid (= ∂L/∂gt_depth) buffer. That kernel's
    // output is never consumed downstream (GT isn't a parameter), and skipping
    // it eliminates a full-resolution C*H*W*4 byte scratch + one kernel launch.
    if (engine().bilagrid_depth.enabled && v_ref_depth.data_ptr() != nullptr &&
        engine().bilagrid_depth.fwd_pre.data_ptr() != nullptr)
    {
        int L = (int)engine().bilagrid_depth.grids.size<1>();
        int gH = (int)engine().bilagrid_depth.grids.size<2>();
        int gW = (int)engine().bilagrid_depth.grids.size<3>();
        // GT depth may have its own (H, W) distinct from render shape. The
        // bilagrid kernel samples at the GT buffer's resolution; v_ref_depth
        // has already been scatter-summed by the per-pixel loss kernel at
        // exactly that resolution, so the two shapes match by construction.
        int H_d = (int)engine().gt.depth.template size<1>();
        int W_d = (int)engine().gt.depth.template size<2>();
        BilagridReader grid_ptr = _bg_reader(engine().bilagrid_depth);
        float* grad_grid_ptr = _bilagrid_pass_grad(
            engine().bilagrid_depth.image_grad, engine().bilagrid_depth.grids,
            C_batch, PoolSlot::EngBgDepthImageGrad, 1);
        float* scalars = engine().bilagrid_depth.scalars.data_ptr();
        const float* depth_pre =
            (const float*)engine().bilagrid_depth.fwd_pre.data_ptr();
        const float* v_depth_out = (const float*)v_ref_depth.data_ptr();
        spirula::bilagrid::ContextKey bg_key_depth{
            spirula::bilagrid::family_id("depth"), H_d, W_d, L, gH, gW};
        spirula::bilagrid::BilagridBwdSelector* dsel =
            _bg_selector_on() ? _bg_selector_for(3) : nullptr;
        const bool depth_timed = bg_timing &&
            g_bg_bwd_timer.prepare(spirula::bilagrid::BWD_DEPTH);
        int d_arm = dsel && (depth_timed || dsel->pinned())
            ? dsel->sample(bg_key_depth) : -1;
        if (depth_timed)
            g_bg_bwd_timer.begin(spirula::bilagrid::BWD_DEPTH, bg_key_depth,
                                 d_arm, kBilagridStream);
        if (d_arm >= 0 &&
            dsel->arms()[d_arm].impl == spirula::bilagrid::BwdImpl::V2Scatter) {
            bilagrid_depth_uniform_sample_backward_v2(
                grid_ptr, depth_pre, scalars, v_depth_out, grad_grid_ptr,
                C_batch, L, gH, gW, H_d, W_d, kBilagridStream, cam_idx_dev);
        } else {
            int tile = d_arm >= 0 ? dsel->arms()[d_arm].target_tile_size : 5;
            bilagrid_depth_uniform_sample_backward_v1(
                grid_ptr, depth_pre, scalars, v_depth_out,
                grad_grid_ptr, /*v_depth=*/nullptr,
                /*N=*/C_batch, L, gH, gW, H_d, W_d,
                tile, kBilagridStream, cam_idx_dev);
        }
        if (depth_timed)
            g_bg_bwd_timer.end(spirula::bilagrid::BWD_DEPTH, kBilagridStream);
    }

    // --- Normal backward (accumulate; discard input grad) ---
    // Same reasoning as depth: v_rgb=nullptr skips the unused gt-side grad
    // kernel, saving a C*H*W*12 byte scratch + one kernel launch.
    if (engine().bilagrid_normal.enabled && v_ref_normal.data_ptr() != nullptr &&
        engine().bilagrid_normal.fwd_pre.data_ptr() != nullptr)
    {
        int L = (int)engine().bilagrid_normal.grids.size<1>();
        int gH = (int)engine().bilagrid_normal.grids.size<2>();
        int gW = (int)engine().bilagrid_normal.grids.size<3>();
        int H_n = (int)engine().gt.normal.template size<1>();
        int W_n = (int)engine().gt.normal.template size<2>();
        BilagridReader grid_ptr = _bg_reader(engine().bilagrid_normal);
        float* grad_grid_ptr = _bilagrid_pass_grad(
            engine().bilagrid_normal.image_grad, engine().bilagrid_normal.grids,
            C_batch, PoolSlot::EngBgNormalImageGrad, 2);
        const float* normal_pre =
            (const float*)engine().bilagrid_normal.fwd_pre.data_ptr();
        const float* v_normal_out = (const float*)v_ref_normal.data_ptr();
        spirula::bilagrid::ContextKey bg_key_normal{
            spirula::bilagrid::family_id("normal"), H_n, W_n, L, gH, gW};
        spirula::bilagrid::BilagridBwdSelector* nsel =
            _bg_selector_on() ? _bg_selector_for(4) : nullptr;
        const bool normal_timed = bg_timing &&
            g_bg_bwd_timer.prepare(spirula::bilagrid::BWD_NORMAL);
        int n_arm = nsel && (normal_timed || nsel->pinned())
            ? nsel->sample(bg_key_normal) : -1;
        if (normal_timed)
            g_bg_bwd_timer.begin(spirula::bilagrid::BWD_NORMAL, bg_key_normal,
                                 n_arm, kBilagridStream);
        if (n_arm >= 0 &&
            nsel->arms()[n_arm].impl == spirula::bilagrid::BwdImpl::V2Scatter) {
            bilagrid_normal_uniform_sample_backward_v2(
                grid_ptr, normal_pre, v_normal_out, grad_grid_ptr,
                C_batch, L, gH, gW, H_n, W_n, kBilagridStream, cam_idx_dev);
        } else {
            int tile = n_arm >= 0 ? nsel->arms()[n_arm].target_tile_size : 5;
            bilagrid_normal_uniform_sample_backward_v1(
                grid_ptr, normal_pre, v_normal_out,
                grad_grid_ptr, /*v_rgb=*/nullptr,
                /*N=*/C_batch, L, gH, gW, H_n, W_n,
                tile, kBilagridStream, cam_idx_dev);
        }
        if (normal_timed)
            g_bg_bwd_timer.end(spirula::bilagrid::BWD_NORMAL, kBilagridStream);
    }
}


// Ensure bilagrid Adam moment buffers are allocated and zeroed for each
// enabled bilagrid type. When quantize_optim is true, g1/g2 storage is uint8
// (1 byte/cell) plus a float4 per 256-cell block holding the {g1 min, g1 max,
// g2 min, g2 max} ranges -- same scheme as the SH optimizer state.
//
// Note: the per-batch image_grad buffer is sized + zeroed per-iter in
// _ensure_bilagrid_batch_grad (called from _engine_bilagrid_backward_hook),
// since its size depends on the current batch size.
void _ensure_bilagrid_optim_state() {
    auto setup = [](DeviceTensor5D<float>& grids,
                    DeviceTensor5D<float>& g1,                 // Adam, !quantize
                    DeviceTensor5D<float>& g2,                 // Adam, !quantize
                    QuantizedAdamState<8, 256>& quant_state,   // Adam, quantize
                    DeviceTensor5D<float>& accum_f,            // AdaGrad, !quantize
                    QuantizedTensorLog<8, 256>& adagrad_quant, // AdaGrad, quantize
                    int  optim_bits,                            // 32 = off, 4 or 8
                    bool use_adagrad,
                    PoolSlot k_ag, PoolSlot k_accum, PoolSlot k_quant,
                    PoolSlot k_g1, PoolSlot k_g2,
                    bool& done) {
        bool quantize_optim = (optim_bits != 32);
        // Gate on the SHAPE descriptor, not data_ptr -- when value_bits=16 the
        // fp32 grids buffer is freed (canonical store is grids_quant) but the
        // optim state is sized off the same dims, so the allocation must
        // still run.
        if (done || grids.size<0>() == 0) return;
        int64_t N = grids.size<0>();
        int64_t L = grids.size<1>(), H = grids.size<2>(), W = grids.size<3>();
        int64_t C = grids.size<4>();
        int64_t numel = N * L * H * W * C;
        if (use_adagrad) {
            if (quantize_optim) {
                constexpr int64_t BLOCK_SIZE =
                    QuantizedTensorLog<8, 256>::kBlockSize;
                int64_t n_blocks = (numel + BLOCK_SIZE - 1) / BLOCK_SIZE;
                adagrad_quant.resize(k_ag, numel, n_blocks);
                adagrad_quant.zero();
            } else {
                accum_f.resize(k_accum, N, L, H, W, C);
                accum_f.zero();
            }
        } else {
            if (quantize_optim) {
                constexpr int64_t BLOCK_SIZE =
                    QuantizedAdamState<8, 256>::kBlockSize;
                int64_t n_blocks = (numel + BLOCK_SIZE - 1) / BLOCK_SIZE;
                quant_state.resize(k_quant, numel, n_blocks);
                quant_state.zero();
            } else {
                g1.resize(k_g1, N, L, H, W, C);
                g1.zero();
                g2.resize(k_g2, N, L, H, W, C);
                g2.zero();
            }
        }
        done = true;
    };
    if (engine().bilagrid_rgb.enabled) {
        setup(engine().bilagrid_rgb.grids,
              engine().bilagrid_rgb.g1, engine().bilagrid_rgb.g2,
              engine().bilagrid_rgb.quant_state,
              engine().bilagrid_rgb.accum_f,
              engine().bilagrid_rgb.adagrad_quant,
              engine().bilagrid_rgb.optim_bits,
              engine().bilagrid_rgb.use_adagrad,
              PoolSlot::EngBgRgbBgAg, PoolSlot::EngBgRgbAccum, PoolSlot::EngBgRgbBgQuant,
              PoolSlot::EngBgRgbG1, PoolSlot::EngBgRgbG2,
              engine().bilagrid_rgb.optim_initialized);
    }
    if (engine().bilagrid_depth.enabled) {
        setup(engine().bilagrid_depth.grids,
              engine().bilagrid_depth.g1, engine().bilagrid_depth.g2,
              engine().bilagrid_depth.quant_state,
              engine().bilagrid_depth.accum_f,
              engine().bilagrid_depth.adagrad_quant,
              engine().bilagrid_depth.optim_bits,
              engine().bilagrid_depth.use_adagrad,
              PoolSlot::EngBgDepthBgAg, PoolSlot::EngBgDepthAccum, PoolSlot::EngBgDepthBgQuant,
              PoolSlot::EngBgDepthG1, PoolSlot::EngBgDepthG2,
              engine().bilagrid_depth.optim_initialized);
    }
    if (engine().bilagrid_normal.enabled) {
        setup(engine().bilagrid_normal.grids,
              engine().bilagrid_normal.g1, engine().bilagrid_normal.g2,
              engine().bilagrid_normal.quant_state,
              engine().bilagrid_normal.accum_f,
              engine().bilagrid_normal.adagrad_quant,
              engine().bilagrid_normal.optim_bits,
              engine().bilagrid_normal.use_adagrad,
              PoolSlot::EngBgNormalBgAg, PoolSlot::EngBgNormalAccum, PoolSlot::EngBgNormalBgQuant,
              PoolSlot::EngBgNormalG1, PoolSlot::EngBgNormalG2,
              engine().bilagrid_normal.optim_initialized);
    }
}

void engine_bilagrid_optim_step(int step, const BilagridStepConfig& cfg) {
    StepTimingScope timing(
        engine().bilagrid_rgb.enabled ? StepPart::Appearance : StepPart::Geometry,
        StepScale::Images);
    _ensure_bilagrid_optim_state();
    int32_t adam_step = step + 1;
    int C_batch = (int)engine().camera.num;
    const int* cam_idx_dev = engine().bilagrid_cur_cam_indices.data_ptr();
    // A step of several passes: every pass's rows, each pass's loss scaled as
    // the splat optimizer scales it (the TV term is the step's, unscaled).
    const BilagridStepRows& rows = engine().bilagrid_rows;
    float grad_scale = 1.0f;
    DeviceVector<int32_t> step_cams;
    if (rows.total > 0) {
        step_cams.resize_dynamic(VramCategory::Appearance,
                                 "eng.bg.step_cam_indices", rows.total);
        backend::memcpy_async(step_cams.data_ptr(), rows.cams.data(),
                              (size_t)rows.total * sizeof(int32_t),
                              backend::MemcpyKind::HostToDevice, kBilagridStream);
        C_batch = rows.total;
        cam_idx_dev = step_cams.data_ptr();
        grad_scale = engine().optim.grad_scale;
    }

    // Single fused pass per bilagrid type: reads the sparse per-batch
    // image_grad, computes the local TV gradient from `grids` neighbors, and
    // applies Adam OR AdaGrad (float or uint8-quantized) in one kernel.
    auto run = [&](int type,
                   DeviceTensor5D<float>& grids,
                   DeviceTensor5D<float>& image_grad,
                   DeviceTensor5D<float>& g1,
                   DeviceTensor5D<float>& g2,
                   QuantizedAdamState<8, 256>& quant_state,
                   DeviceTensor5D<float>& accum_f,
                   QuantizedTensorLog<8, 256>& adagrad_quant,
                   QuantizedTensor<16, 256>& grids_quant,
                   int  optim_bits,
                   int  value_bits,
                   bool use_adagrad,
                   int N, int L, int H, int W, int C,
                   float lr, float tv_weight) {
        if (lr <= 0.0f) return;
        if (image_grad.data_ptr() == nullptr) return;
        // No pass of this step wrote it: the buffer is an earlier step's.
        if (rows.total > 0 && !(rows.sized >> type & 1u)) return;
        const bool quantize_optim = (optim_bits != 32);
        const bool value_quantize = (value_bits != 32);
        // When value_quantize, grids.data_ptr() is null (freed after init);
        // the kernel reads/writes via grids_quant. Otherwise grids is fp32.
        float*    grids_fp32 = value_quantize ? nullptr            : grids.data_ptr();
        uint16_t* grids_q16  = value_quantize ? (uint16_t*)grids_quant.packed_ptr() : nullptr;
        float2*   value_bnd  = value_quantize ? grids_quant.bounds_ptr() : nullptr;
        if (!value_quantize && grids_fp32 == nullptr) return;
        if (use_adagrad) {
#ifndef SS_BACKEND_VULKAN
            static const bool reference = spirula::env_on("INSTANTGS_REFERENCE_GRID");
            const bool compact = optim_bits == 8 && value_bits == 16;
            if (engine().instant && !reference && type == 0 && (compact || (!quantize_optim && !value_quantize)) &&
                C == 9 && L == 8 && H == 16 && W == 16 && C_batch > 0 && C_batch <= 32 &&
                spirula::instant_grid_supported()) {
                auto& w = engine().instant_grid;
                if (w.steps && (w.lr != lr || w.tv != tv_weight)) _engine_instant_grid_flush();
                if (!w.applied.data_ptr()) {
                    w.applied.resize_dynamic(VramCategory::Appearance, "eng.bg.instant.applied", N);
                    w.applied.zero();
                }
                w.lr = lr;
                w.tv = tv_weight;
                const int target = w.steps + 1;
                const bool flush = target >= 8 || step % 8 == 0;
                if (compact)
                    spirula::instant_grid_compact(grids_q16, value_bnd, adagrad_quant.packed_ptr(),
                        adagrad_quant.bounds_ptr(), image_grad.data_ptr(), cam_idx_dev, N, C_batch,
                        lr, tv_weight, grad_scale, w.applied.data_ptr(), target, flush);
                else
                    spirula::instant_grid_step(grids_fp32, accum_f.data_ptr(), image_grad.data_ptr(),
                        cam_idx_dev, N, C_batch, lr, tv_weight, grad_scale, w.applied.data_ptr(), target, flush);
                w.steps = flush ? 0 : target;
                return;
            }
            if (engine().instant && type == 0) _engine_instant_grid_flush();
#endif
            fused_bilagrid_tv_adagrad(
                grids_fp32, grids_q16, value_bnd,
                quantize_optim ? nullptr : accum_f.data_ptr(),
                quantize_optim ? adagrad_quant.packed_ptr() : nullptr,
                quantize_optim ? adagrad_quant.bounds_ptr() : nullptr,
                image_grad.data_ptr(),
                cam_idx_dev,
                N, C_batch, C, L, H, W,
                lr, tv_weight, grad_scale,
                quantize_optim, optim_bits, value_quantize, kBilagridStream);
        } else {
            fused_bilagrid_tv_adam(
                grids_fp32, grids_q16, value_bnd,
                quantize_optim ? nullptr : g1.data_ptr(),
                quantize_optim ? nullptr : g2.data_ptr(),
                quantize_optim ? quant_state.packed_ptr() : nullptr,
                quantize_optim ? quant_state.bounds_ptr() : nullptr,
                image_grad.data_ptr(),
                cam_idx_dev,
                N, C_batch, C, L, H, W,
                lr, tv_weight, grad_scale, adam_step,
                quantize_optim, optim_bits, value_quantize, kBilagridStream);
        }
    };

    auto& brgb = engine().bilagrid_rgb;
    auto& bdep = engine().bilagrid_depth;
    auto& bnor = engine().bilagrid_normal;
    // (N, L, H, W, C). Under value quantization `grids` stays alive as a
    // shape-only descriptor (null data), so its sizes are always valid.
    auto get_dims = [](auto& bg) {
        return std::make_tuple(
            (int)bg.grids.template size<0>(),
            (int)bg.grids.template size<1>(),
            (int)bg.grids.template size<2>(),
            (int)bg.grids.template size<3>(),
            (int)bg.grids.template size<4>());
    };
    {
        auto [N, L, H, W, C] = get_dims(brgb);
        run(0, brgb.grids, brgb.image_grad, brgb.g1, brgb.g2,
            brgb.quant_state, brgb.accum_f, brgb.adagrad_quant,
            brgb.grids_quant,
            brgb.optim_bits, brgb.value_bits, brgb.use_adagrad,
            N, L, H, W, C,
            cfg.lr_rgb, cfg.tv_weight_rgb);
    }
    {
        auto [N, L, H, W, C] = get_dims(bdep);
        run(1, bdep.grids, bdep.image_grad, bdep.g1, bdep.g2,
            bdep.quant_state, bdep.accum_f, bdep.adagrad_quant,
            bdep.grids_quant,
            bdep.optim_bits, bdep.value_bits, bdep.use_adagrad,
            N, L, H, W, C,
            cfg.lr_depth, cfg.tv_weight_depth);
    }
    {
        auto [N, L, H, W, C] = get_dims(bnor);
        run(2, bnor.grids, bnor.image_grad, bnor.g1, bnor.g2,
            bnor.quant_state, bnor.accum_f, bnor.adagrad_quant,
            bnor.grids_quant,
            bnor.optim_bits, bnor.value_bits, bnor.use_adagrad,
            N, L, H, W, C,
            cfg.lr_normal, cfg.tv_weight_normal);
    }
}
