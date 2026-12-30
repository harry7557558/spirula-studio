// Engine forward pass + debug forward.

#include "engine/Engine.h"

#include "engine/EngineCommon.h"
#include "engine/EngineInternal.h"
#include "engine/EngineState.h"

#include "core/Env.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <optional>
#include <stdexcept>
#include <string>


extern void _engine_background_forward();
extern void _engine_color_space_forward();
extern void _engine_ppisp_forward_current();


void engine_release_screen_buffers() {
    // Drop the views FIRST: they point into the pool slots below, and
    // anything that read them after the free would be reading freed memory.
    engine().fwd.splats_s.clear();
    DevicePool::global().free_dynamic_prefix(
        std::string(slot_name(PoolSlot::ProjScreen)) + ".");
}

void engine_set_bin_tile_size(int pixels) {
    if (pixels != 0 && macro_log2_from_pixels(pixels) < 0)
        throw std::runtime_error(
            "bin tile size " + std::to_string(pixels) +
            " is not a power of two in [" +
            std::to_string(bin_tile_x(kMacroLog2Min)) + ", " +
            std::to_string(bin_tile_x(kMacroLog2Max)) + "]");
    engine().bin_tile_request = pixels;
    engine().bin_tile_auto.clear();
}

namespace {
using BinTileChoice = EngineState::BinTileChoice;

BinTileChoice& bin_choice() {
    return engine().bin_tile_auto[((uint64_t)engine().camera.width << 32) |
                                  (uint32_t)engine().camera.height];
}
}  // namespace

// Window and margin come from the noise floor: repeated runs vary ~4% where
// the binning matters and ~28% on a scene too small for it to, so 6% over a
// 4-step mean adopts on the former and stays put on the latter.
namespace {
constexpr int    kBinTileWindow = 4;    // observations averaged per decision
constexpr int    kBinTileWarmup = 2;    // discarded after a granularity change
constexpr double kBinTileMargin = 0.06;
constexpr int    kBinTileRetry  = 40;   // windows before re-probing after a
                                        // rejection -- splat size drifts, so
                                        // a rejected direction is retried
constexpr int    kBinTileNext   = 1;    // ... but an accepted one right away
// No coarser bin is tried below (1 + 1/2)^2 pairs per visible splat: under a
// footprint of half a tile, doubling it cuts pairs by under a third while each
// micro tile's scan grows 4x (5M splats at 432 px probed 128 px: device lost).
constexpr double kCoarsenMinPairs = 2.25;
// A coarser trial this much slower than its baseline has already lost.
constexpr double kBinTileAbort  = 2.0;
// A size no training step searches -- the viewer's, a preview's -- is forward
// only. 30M splats at three zooms: within 6% of best at 16 px, 5.4x it at 64.
constexpr int    kMacroLog2Render = 1;

// Halving the binning tile turns p pairs a splat -- a footprint of sqrt(p) - 1
// tiles -- into (2 sqrt(p) - 1)^2.
double finer_pairs_ratio(double pairs_per_splat) {
    const double p = std::max(1.0, pairs_per_splat);
    const double side = 2.0 * std::sqrt(p) - 1.0;
    return side * side / p;
}

// A finer bin's pairs must fit a tenth of the device memory still free: the
// pool keeps what a trial took, and a few percent of speed is not worth the run.
constexpr double kBinTileFreeShare = 0.1;

// The pool's bytes a splat-tile pair costs: its list entry, and unbanded
// (under 6M pairs, intersect_bands_for) the sort's 20 beside it.
double finer_bin_bytes(double pairs_per_splat) {
    const double now = (double)engine().isect_peak_count;
    const double finer = now * finer_pairs_ratio(pairs_per_splat);
    return (finer - now) * (finer <= 6e6 ? 24.0 : 4.0);
}

bool finer_bin_fits(double pairs_per_splat) {
    const backend::MemoryUsage mu = backend::memory_usage();
    if (!mu.has_used || !mu.has_total || mu.total_bytes <= mu.used_bytes) return true;
    return finer_bin_bytes(pairs_per_splat) <=
           kBinTileFreeShare * (double)(mu.total_bytes - mu.used_bytes);
}

// A finer size that lost twice running by twice the margin is not tried again
// where it would grow the pool, until splats have shrunk against the tile.
// Twice: one slow view read 16 px 30% over 32 px in a run where they tie.
bool finer_lost(const BinTileChoice& c, int from, double pairs_per_splat) {
    return c.finer_losses[from] >= 2 && pairs_per_splat >= 0.7 * c.finer_loss_pairs[from];
}

bool finer_trial_hopeless(const BinTileChoice& c) {
    return finer_lost(c, c.macro_log2, c.pairs_typical) &&
           c.step_pairs * finer_pairs_ratio(c.pairs_typical) >
               (double)engine().isect_peak_count;
}

bool bin_tile_log() {
    static const bool on = [] {
        const char* v = spirula::env("BIN_TILE_LOG");
        return v && v[0] && v[0] != '0';
    }();
    return on;
}
}  // namespace

void engine_bin_tile_observe(double step_seconds) {
    if (engine().bin_tile_request != 0) return;
    BinTileChoice& c = bin_choice();
    if (c.probing == 1 && c.dir > 0 && step_seconds > kBinTileAbort * c.base) {
        if (bin_tile_log())
            std::fprintf(stderr, "[bin-tile] %d px %.1f ms vs %d px %.1f ms -- abort\n",
                         bin_tile_x(c.macro_log2), 1e3 * step_seconds,
                         bin_tile_x(c.from), 1e3 * c.base);
        c.macro_log2 = c.from;
        c.probing = 0;
        c.dir = -c.dir;
        c.wait = kBinTileRetry;
        c.warmup = kBinTileWarmup;
        c.have = 0;
        c.sum = c.pairs_sum = c.slowest = 0.0;
        return;
    }
    if (c.warmup > 0) { --c.warmup; return; }
    c.sum += step_seconds;
    c.slowest = std::max(c.slowest, step_seconds);
    c.pairs_sum += (double)engine().isect_last_count;
    if (++c.have < kBinTileWindow) return;
    // Without the window's slowest step: one in 64 reads 8 ms long (the Vulkan
    // params ring wrapping), and a baseline that caught it lost any trial by 15%.
    const double cost = (c.sum - c.slowest) / (c.have - 1);
    if (c.probing != 1) c.step_pairs = c.pairs_sum / c.have;
    c.sum = c.pairs_sum = c.slowest = 0.0;
    c.have = 0;

    // A/B/A: splat size moves fast enough early on that one window drifts
    // ~16% from the next, more than the margin. Bracketing the trial and
    // comparing against the mean of the two cancels drift linear over it.
    switch (c.probing) {
    case 0: {  // baseline before
        c.base = cost;
        c.from = c.macro_log2;
        if (--c.wait > 0) return;
        const int next = c.macro_log2 + c.dir;
        if (next < std::max(c.floor, kMacroLog2Min) || next > kMacroLog2Max ||
            (c.dir > 0 && c.pairs_per_splat < kCoarsenMinPairs) ||
            (c.dir < 0 && (finer_trial_hopeless(c) || !finer_bin_fits(c.pairs_typical)))) {
            c.dir = -c.dir;
            c.wait = kBinTileRetry;
            return;
        }
        if (c.dir < 0) {
            c.mark = DevicePool::global().arena_mark(PoolPhase::TileIsect, PoolSlot::IsectFlatA);
            c.mark_isects = engine().isect_peak_count;
            c.mark_train_isects = engine().isect_train_count;
        }
        c.macro_log2 = next;
        c.probing = 1;
        c.warmup = kBinTileWarmup;
        return;
    }
    case 1:  // the trial
        c.trial = cost;
        c.macro_log2 = c.from;
        c.probing = 2;
        c.warmup = kBinTileWarmup;
        return;
    default: {  // baseline after -> decide
        const int probed = c.from + c.dir;
        const double base = 0.5 * (c.base + cost);
        const bool better = c.trial < base * (1.0 - kBinTileMargin);
        if (bin_tile_log())
            std::fprintf(stderr,
                         "[bin-tile] %d px %.1f ms vs %d px %.1f ms -- %s\n",
                         bin_tile_x(probed), 1e3 * c.trial,
                         bin_tile_x(c.from), 1e3 * base,
                         better ? "keep" : "revert");
        if (c.dir < 0) {
            const bool lost = c.trial >= base * (1.0 + 2.0 * kBinTileMargin);
            c.finer_losses[c.from] = lost ? c.finer_losses[c.from] + 1 : 0;
            c.finer_loss_pairs[c.from] = c.pairs_typical;
            if (!better) {
                // The pool grew for pairs this size will not make again.
                DevicePool::global().arena_release(PoolPhase::TileIsect, c.mark,
                                                   PoolSlot::IsectFlatA);
                engine().isect_peak_count = c.mark_isects;
                engine().isect_train_count = c.mark_train_isects;
            }
        }
        c.probing = 0;
        c.base = cost;
        if (better) {
            c.macro_log2 = probed;
            c.wait = kBinTileNext;
            c.warmup = kBinTileWarmup;
        } else {
            c.dir = -c.dir;
            c.wait = kBinTileRetry;
        }
        return;
    }
    }
}

int engine_bin_macro_log2() {
    const auto& bin = bin_choice();
    if (engine().bin_tile_request != 0)
        return std::max(macro_log2_from_pixels(engine().bin_tile_request), bin.floor);
    return bin.searched ? bin.macro_log2 : std::max(kMacroLog2Render, bin.floor);
}

void engine_bin_tile_claim() { bin_choice().searched = true; }

int64_t engine_bin_finer_isects() {
    const BinTileChoice& c = bin_choice();
    const int floor = std::max(c.floor, kMacroLog2Min);
    if (engine().bin_tile_request != 0 || !c.searched || c.pairs_typical <= 0.0 ||
        c.macro_log2 - 1 < floor || finer_trial_hopeless(c) || !finer_bin_fits(c.pairs_typical))
        return 0;
    // A size that is adopted has the next one tried at once: both, unless the
    // second has already lost from there.
    double ratio = finer_pairs_ratio(c.pairs_typical);
    const double pairs = c.pairs_typical * ratio;
    if (c.macro_log2 - 2 >= floor && !finer_lost(c, c.macro_log2 - 1, pairs))
        ratio *= finer_pairs_ratio(pairs);
    return (int64_t)((double)engine().isect_train_count * ratio);
}

static void finish_render(bool ppisp_in_forward, bool ppisp_after_encode) {
    auto& e = engine();
    auto& f = e.fwd;
    f.geometry_rgb = {};
    if (f.instant_frame.rgb) {
        // Only the extra geometry pass owns the depth, distortion and transmittance gradients.
        f.geometry_rgb = f.raw_rgb;
        f.raw_rgb = DeviceTensor3D<float3>(reinterpret_cast<float3*>(f.instant_frame.rgb),
            e.camera.num, e.camera.height, e.camera.width);
        std::get<0>(f.renders) = f.raw_rgb;
        f.instant_frame = {};
    }
    // render -> bg -> [PPISP] -> encode -> [PPISP] -> bilagrid -> [PPISP] ->
    // loss. The stages before the grid run here, so eval and viewer renders get
    // them too; only the arming flags let PPISP in.
    const AppearancePpisp fused_ppisp =
        ppisp_in_forward     ? AppearancePpisp::BeforeEncode
        : ppisp_after_encode ? AppearancePpisp::AfterEncode
                             : AppearancePpisp::Off;
    if (!_engine_appearance_forward(fused_ppisp)) {
        if (engine().background.enabled) _engine_background_forward();
        if (ppisp_in_forward) _engine_ppisp_forward_current();
        _engine_color_space_forward();
    }

}

void forward_3dgs(
    std::string primitive,   // "3dgs", "mip", "3dgut", "2dgs"
    int sh_degree,
    bool packed,
    bool output_median,      // also emit per-pixel median depth
    int dist_type_int,       // distortion channel set (DistortionType); emits D = W*S - C^2
    bool output_normal,
    int sb_lobes
) {
    // Read-and-clear, like the pending flags below. A stochastic frame renders
    // no median, distortion or score.
    const bool stochastic = engine().stochastic.armed && engine().camera.num == 1;
    engine().stochastic.armed = false;
    engine().stochastic.last_frames = 0;
    if (stochastic) {
        output_median = false;
        dist_type_int = 0;
    }
    const DistortionType dist_type = (DistortionType)dist_type_int;
    output_normal = output_normal || dist_has_normal(dist_type);
    engine().primitive = primitive;
    engine().sh_degree = sh_degree;
    engine().sb_active = sb_lobes < 0 ? ColorBasis::kMaxSbLobes : sb_lobes;
    engine().packed = packed;
    // Read-and-clear up front so a throw below cannot leave it armed for the
    // next render, which has no reason to want the transform.
    const bool output_depth = !engine().fwd.skip_depth_pending;
    engine().fwd.skip_depth_pending = false;
    // The scores exist from the first optimizer step on.
    const bool output_score = !stochastic && engine().fwd.score_pending &&
                              engine().optim.accum_buffer.data_ptr() != nullptr;
    engine().fwd.score_pending = false;
    engine().fwd.image_fmt = engine().fwd.image_fmt_pending;
    engine().fwd.image_fmt_pending = PixelFormat::F32;
    const bool ppisp_in_forward = engine().ppisp.forward_pending;
    const bool ppisp_after_encode = engine().ppisp.forward_pending_after_encode;
    engine().ppisp.forward_pending = false;
    engine().ppisp.forward_pending_after_encode = false;

    // The stashed screen gradients live in the arena the intersect below
    // reuses, so this view is already dead. Dropping it turns a stale
    // fused-optim read into that step's "v_splats_s not stashed" error.
    engine().fwd.v_splats_s.clear();
    engine().fwd.accum_weight = DeviceVector<float>();
    engine().fwd.accum_mode = DensifyAccumMode::None;

    if (!engine().fwd.instant_frame.rgb || !engine().optim.use_fused_proj_bwd_optim)
        engine().ensure_instant_snapshot();
    std::vector<DeviceTensorFloat2D> in_splats = {
        DeviceTensorFloat2D(engine().world.means),         // [N, 3]
        DeviceTensorFloat2D(engine().world.quats),         // [N, 4]
        DeviceTensorFloat2D(engine().world.scales),        // [N, 3]
        DeviceTensorFloat2D(engine().world.opacities),     // [N, 1]
        DeviceTensorFloat2D(engine().world.features_dc),   // [N, 3]
        DeviceTensorFloat2D(engine().world.features_sh),   // [N, K * 3]
    };
    engine().fwd.splats_w = in_splats;

    DeviceTensor2D<uint2> aabb_q;
    DeviceTensorFloat2D depths_nd;

    // Allocate and zero radii buffer before projection (kernel uses atomicMax).
    // In sub-batched mode, projection runs once per sub-batch; the optim step's
    // scale-agnostic-mean term uses radii as the dimensionless screen-size
    // denominator (lr * grad / (radii*0.6f)) -- if radii is 0 (splat absent
    // from the *last* sub-batch's camera), the means update divides by
    // ~eps and sends splats to infinity, so we must accumulate the
    // atomicMax across sub-batches by zeroing ONLY on the first one.
    // engine().optim.skip_grad_zero mirrors that same "is this the first
    // sub-batch of the train step?" flag and is set by the sub-batch
    // dispatcher in EngineTrainStep.cpp.
    engine().optim.radii.resize(PoolSlot::EngRadii, engine().max_num_splats);
    if (!engine().optim.skip_grad_zero) {
        engine().optim.radii.zero();
    }

    if (engine().fwd.instant_frame.rgb && engine().optim.use_fused_proj_bwd_optim) {
        auto& f = engine().fwd;
        f.renders = {};
        f.distortions = {};
        f.rgb_fmt = PixelFormat::F32;
        f.raw_rgb = {};
        f.raw_rgb16 = {};
        f.dist_type = DistortionType::None;
        if (f.instant_frame.depth)
            std::get<1>(f.renders) = DeviceTensor3D<float>(f.instant_frame.depth, engine().camera.num,
                engine().camera.height, engine().camera.width);
        f.render_Ts = DeviceTensor3D<float>(f.instant_frame.transmission, engine().camera.num,
            engine().camera.height, engine().camera.width);
        f.render_median = {};
        finish_render(ppisp_in_forward, ppisp_after_encode);
        return;
    }

    // SH VALUE-quant pointers. When sh_value_bits != 32, the canonical SH
    // storage lives in engine().world.features_sh_quant{8,16}{,_fpbo} (the
    // FPBO-layout variant when use_fused_proj_bwd_optim is on; cell-block
    // otherwise). The projection forward kernels read from these via the
    // codec when their VALUE_BITS template is non-32.
    std::optional<DeviceVector<uint8_t>> sh_value_packed_opt = std::nullopt;
    std::optional<DeviceVector<float2>> sh_value_bounds_opt = std::nullopt;
    const int sh_value_bits = engine().world.sh_value_bits;
    const uint32_t num_sh_buffer = (uint32_t)engine().num_sh;
    // sh_bounds_stride selects the packed-SH layout the kernels address with:
    // 256 = per-cell-block AoS, 0 = FPBO (docs/notes/sh-quant-layout.md).
    int64_t sh_bounds_stride = 0;
    if (sh_value_bits == 8) {
        auto pick = [&](auto& vq) {
            if (!vq.initialized()) return;
            sh_value_packed_opt = DeviceVector<uint8_t>(vq.packed_ptr(), vq.packed_bytes());
            sh_value_bounds_opt = DeviceVector<float2>(vq.bounds_ptr(), vq.n_bounds);
        };
        if (engine().world.features_sh_quant8_fpbo.initialized()) {
            pick(engine().world.features_sh_quant8_fpbo);
            sh_bounds_stride = 0;  // FPBO layout
        } else {
            pick(engine().world.features_sh_quant8);
            sh_bounds_stride = 256;
        }
    } else if (sh_value_bits == 16) {
        auto pick = [&](auto& vq) {
            if (!vq.initialized()) return;
            sh_value_packed_opt = DeviceVector<uint8_t>(vq.packed_ptr(), vq.packed_bytes());
            sh_value_bounds_opt = DeviceVector<float2>(vq.bounds_ptr(), vq.n_bounds);
        };
        if (engine().world.features_sh_quant16_fpbo.initialized()) {
            pick(engine().world.features_sh_quant16_fpbo);
            sh_bounds_stride = 0;  // FPBO layout
        } else {
            pick(engine().world.features_sh_quant16);
            sh_bounds_stride = 256;
        }
    }

    const ColorBasis color = engine_color();
    const bool has_tile_mask = engine().fwd.tile_active.data_ptr() != nullptr;
    DeviceVector<float> proj_radii =
        has_tile_mask ? DeviceVector<float>() : engine().optim.radii;

    // --- Projection ---
    std::optional<StepTimingScope> timing;
    timing.emplace(StepPart::Render, StepScale::Splats);
    if (packed) {
        DeviceVector<int32_t> cam_ids, gauss_ids;
        DeviceVector<uint2> aabb_vec;
        DeviceVector<float> depths_vec;

        if (primitive == "3dgs") {
            auto [a, b, c, d, e] = projection_3dgs_packed_forward(
                engine().cur_num_splats, color, in_splats,
                engine().camera.viewmats, engine().camera.intrins,
                (uint32_t)engine().camera.width, (uint32_t)engine().camera.height,
                engine().camera.model_str,
        engine().camera.distortion_str, engine().camera.dist_coeffs,
                proj_radii,
                sh_value_packed_opt, sh_value_bounds_opt, num_sh_buffer, sh_value_bits, sh_bounds_stride);
            cam_ids = a; gauss_ids = b; aabb_vec = c; depths_vec = d;
            engine().fwd.splats_s = e;
        } else if (primitive == "mip") {
            auto [a, b, c, d, e] = projection_mip_packed_forward(
                engine().cur_num_splats, color, in_splats,
                engine().camera.viewmats, engine().camera.intrins,
                (uint32_t)engine().camera.width, (uint32_t)engine().camera.height,
                engine().camera.model_str,
        engine().camera.distortion_str, engine().camera.dist_coeffs,
                proj_radii,
                sh_value_packed_opt, sh_value_bounds_opt, num_sh_buffer, sh_value_bits, sh_bounds_stride);
            cam_ids = a; gauss_ids = b; aabb_vec = c; depths_vec = d;
            engine().fwd.splats_s = e;
        } else if (engine_primitive_eval3d(primitive)) {
            auto fn = primitive == "2dgs" ? projection_2dgs_packed_forward
                                          : projection_3dgut_packed_forward;
            auto [a, b, c, d, e] = fn(
                engine().cur_num_splats, color, in_splats,
                engine().camera.viewmats, engine().camera.intrins,
                (uint32_t)engine().camera.width, (uint32_t)engine().camera.height,
                engine().camera.model_str,
        engine().camera.distortion_str, engine().camera.dist_coeffs,
                proj_radii,
                sh_value_packed_opt, sh_value_bounds_opt, num_sh_buffer, sh_value_bits, sh_bounds_stride);
            cam_ids = a; gauss_ids = b; aabb_vec = c; depths_vec = d;
            engine().fwd.splats_s = e;
        } else {
            throw std::runtime_error("engine_forward: unknown primitive: " + primitive);
        }

        // Backward launchers tell packed from [C, N] by non-null ids, and a
        // pool slot first sized at nnz == 0 is null: keep a live 0-size view.
        auto keep_packed = [](DeviceVector<int32_t>& ids, PoolSlot slot) {
            if (ids.data_ptr()) return;
            ids.resize(slot, 1);
            ids = DeviceVector<int32_t>(ids.data_ptr(), 0);
        };
        keep_packed(cam_ids, PoolSlot::ProjCameraIds);
        keep_packed(gauss_ids, PoolSlot::ProjGaussianIds);
        engine().fwd.camera_ids = cam_ids;
        engine().fwd.gaussian_ids = gauss_ids;
        engine().fwd.aabb = vec_to_2d_aabb(aabb_vec);  // [nnz, 1] view for backward
        aabb_q = engine().fwd.aabb;
        depths_nd = DeviceTensorFloat2D(depths_vec);      // [nnz]   for intersect
    } else {
        DeviceTensor2D<uint2> aabb_2d;
        DeviceTensor2D<float> depths_2d;  // [C, N] — sorting depths per camera

        if (primitive == "3dgs") {
            auto [a, b, c] = projection_3dgs_forward(
                engine().cur_num_splats, color, in_splats,
                engine().camera.viewmats, engine().camera.intrins,
                (uint32_t)engine().camera.width, (uint32_t)engine().camera.height,
                engine().camera.model_str,
        engine().camera.distortion_str, engine().camera.dist_coeffs,
                proj_radii,
                sh_value_packed_opt, sh_value_bounds_opt, num_sh_buffer, sh_value_bits, sh_bounds_stride);
            aabb_2d = a; depths_2d = b;
            engine().fwd.splats_s = c;
        } else if (primitive == "mip") {
            auto [a, b, c] = projection_mip_forward(
                engine().cur_num_splats, color, in_splats,
                engine().camera.viewmats, engine().camera.intrins,
                (uint32_t)engine().camera.width, (uint32_t)engine().camera.height,
                engine().camera.model_str,
        engine().camera.distortion_str, engine().camera.dist_coeffs,
                proj_radii,
                sh_value_packed_opt, sh_value_bounds_opt, num_sh_buffer, sh_value_bits, sh_bounds_stride);
            aabb_2d = a; depths_2d = b;
            engine().fwd.splats_s = c;
        } else if (engine_primitive_eval3d(primitive)) {
            auto fn = primitive == "2dgs" ? projection_2dgs_forward
                                          : projection_3dgut_forward;
            auto [a, b, c] = fn(
                engine().cur_num_splats, color, in_splats,
                engine().camera.viewmats, engine().camera.intrins,
                (uint32_t)engine().camera.width, (uint32_t)engine().camera.height,
                engine().camera.model_str,
        engine().camera.distortion_str, engine().camera.dist_coeffs,
                proj_radii,
                sh_value_packed_opt, sh_value_bounds_opt, num_sh_buffer, sh_value_bits, sh_bounds_stride);
            aabb_2d = a; depths_2d = b;
            engine().fwd.splats_s = c;
        } else {
            throw std::runtime_error("engine_forward: unknown primitive: " + primitive);
        }

        engine().fwd.camera_ids = DeviceVector<int32_t>();
        engine().fwd.gaussian_ids = DeviceVector<int32_t>();
        engine().fwd.aabb = aabb_2d;                           // [C, N] for backward
        aabb_q = aabb_2d;
        depths_nd = DeviceTensorFloat2D(depths_2d);            // [C, N] -> numel=C*N for intersect
    }

    // --- Tile intersection (ellipse mode) ---
    DeviceVector<int32_t>* image_ids_ptr = nullptr;
    if (packed && engine().fwd.camera_ids.data_ptr() != nullptr)
        image_ids_ptr = &engine().fwd.camera_ids;

    // Handing the projected conic to the intersector buys the tighter
    // ellipse-vs-tile test instead of the conservative AABB one. The eval3d
    // rasterizers draw the splat itself, and are binned by its own footprint.
    ProjEllipseView ellipse = proj_ellipse_view(
        engine().fwd.splats_s[0].data_ptr(), engine_primitive_eval3d(primitive));
    FootprintView footprint;
    if (engine_primitive_eval3d(primitive))
        footprint = footprint_view(
            in_splats, packed ? engine().fwd.gaussian_ids.data_ptr() : nullptr,
            engine().camera.viewmats, engine().camera.dist_coeffs,
            engine().camera.model_str, engine().camera.distortion_str, primitive == "2dgs");
    else
        ellipse.max_sigma = engine().fwd.kernel_cut;
    // A panorama's 2D splats wrap round its seam (fx = width / 2 pi: one turn is the width).
    const float wrap_x =
        !engine_primitive_eval3d(primitive) &&
                engine().camera.model == CameraModelType::EQUIRECTANGULAR
            ? (float)engine().camera.width : 0.0f;
    ellipse.wrap_x = engine().fwd.wrap_x = wrap_x;
    ellipse.by_tile_only = stochastic && !_engine_stochastic_depth_sorted();

    auto& bin = bin_choice();
    engine().fwd.macro_log2 = engine_bin_macro_log2();
    if (has_tile_mask) {
        DeviceVector<int32_t>* gauss_ids_ptr =
            (packed && engine().fwd.gaussian_ids.data_ptr() != nullptr)
                ? &engine().fwd.gaussian_ids : nullptr;
        accumulate_active_radii(
            engine().cur_num_splats, (uint32_t)engine().camera.num,
            engine().world.means, engine().world.scales, engine().world.opacities,
            engine().camera.viewmats, aabb_q,
            (uint32_t)engine().camera.width, (uint32_t)engine().camera.height,
            image_ids_ptr, gauss_ids_ptr,
            engine().fwd.tile_active.data_ptr(), engine().fwd.macro_log2,
            engine().optim.radii
        );
    }
    const int macro_before = engine().fwd.macro_log2;
    timing.reset();
    timing.emplace(StepPart::Render, StepScale::SplatsPixels);

    auto [isect_ids, flatten_ids, tile_offsets] = do_intersect_tile_generic(
        aabb_q, depths_nd, ellipse, footprint,
        (uint32_t)engine().camera.num,
        engine().camera.intrins,
        (uint32_t)engine().camera.width,
        (uint32_t)engine().camera.height,
        image_ids_ptr,
        engine().fwd.tile_active.data_ptr(),
        engine().fwd.macro_log2
    );

    if (bin.probing != 1 && engine().fwd.macro_log2 == bin.macro_log2) {
        bin.pairs_per_splat = (double)flatten_ids.size() /
                              (double)std::max<int64_t>(depths_nd.numel(), 1);
        bin.pairs_typical = bin.typical_at == bin.macro_log2
            ? 0.9 * bin.pairs_typical + 0.1 * bin.pairs_per_splat : bin.pairs_per_splat;
        bin.typical_at = bin.macro_log2;
    }
    engine().isect_peak_pairs = std::max(engine().isect_peak_pairs, (int64_t)depths_nd.numel());
    engine().isect_peak_count = std::max(engine().isect_peak_count, (int64_t)flatten_ids.size());
    engine().isect_last_count = (int64_t)flatten_ids.size();
    if (engine().in_train_step) {
        engine().isect_train_pairs =
            std::max(engine().isect_train_pairs, (int64_t)depths_nd.numel());
        engine().isect_train_count =
            std::max(engine().isect_train_count, (int64_t)flatten_ids.size());
        engine().isect_train_last = (int64_t)flatten_ids.size();
    }
    if (engine().fwd.macro_log2 > macro_before) {
        // The intersect had to coarsen. That size is now a floor, and any
        // search state below it measured a setting this run cannot use.
        bin.floor = engine().fwd.macro_log2;
        bin.macro_log2 = std::max(bin.macro_log2, bin.floor);
        bin.from = bin.macro_log2;
        bin.probing = 0;
        bin.have = 0;
        bin.sum = bin.pairs_sum = bin.slowest = 0.0;
        bin.warmup = kBinTileWarmup;
    }

    engine().fwd.tile_offsets = tile_offsets;
    engine().fwd.flatten_ids = flatten_ids;
    // One shot: whoever wants tiles skipped sets the map immediately before
    // the forward, so a later preview or viewer render cannot inherit it.
    engine().fwd.tile_active = DeviceVector<int32_t>();

    SplatScoreRender score;
    if (output_score) {
        const auto& ls = engine().learned_score;
        engine().fwd.render_score.resize(PoolSlot::RenderScore, engine().camera.num,
                                         engine().camera.height, engine().camera.width);
        score.score = engine().optim.accum_buffer.data_ptr();
        score.out = engine().fwd.render_score.data_ptr();
        score.exponent = 1.0f / ls.power;
        score.prior = std::exp(ls.log_prior);
    } else {
        engine().fwd.render_score = DeviceTensor3D<float>();
    }

    // --- Rasterization forward ---
    RenderOutput::TensorTuple renders;
    RenderOutput::TensorTuple distortions;
    DeviceTensor3D<float> render_Ts;
    DeviceTensor3D<int32_t> last_ids;
    DeviceTensor3D<float> render_median;

    if (stochastic) {
        const int kind = !engine_primitive_eval3d(primitive) ? 0 : primitive == "2dgs" ? 2 : 1;
        auto [r, rTs] = rasterize_stochastic_fwd(
            kind, output_normal, output_depth, engine().cur_num_splats,
            in_splats, engine().fwd.splats_s, engine().fwd.gaussian_ids, depths_nd,
            engine().camera.viewmats, engine().camera.intrins,
            engine().camera.model_str, engine().camera.distortion_str,
            engine().camera.dist_coeffs, aabb_q,
            (uint32_t)engine().camera.width, (uint32_t)engine().camera.height,
            tile_offsets, flatten_ids, engine().fwd.macro_log2,
            _engine_stochastic_frame(primitive, sh_degree, output_normal, !ellipse.by_tile_only),
            engine().fwd.kernel_cut);
        renders = r; render_Ts = rTs;
    } else if (primitive == "3dgs") {
        auto [r, rTs, lids, dist, med] = rasterize_to_pixels_3dgs_fwd(
            engine().cur_num_splats,
            in_splats, engine().fwd.splats_s, engine().fwd.gaussian_ids,
            (uint32_t)engine().camera.width, (uint32_t)engine().camera.height,
            tile_offsets, flatten_ids, engine().fwd.macro_log2,
            dist_type, output_median, output_depth, score, engine().fwd.kernel_cut, wrap_x);
        renders = r; render_Ts = rTs; last_ids = lids; render_median = med; distortions = dist;
    } else if (primitive == "mip") {
        auto [r, rTs, lids, dist, med] = rasterize_to_pixels_mip_fwd(
            engine().cur_num_splats,
            in_splats, engine().fwd.splats_s, engine().fwd.gaussian_ids,
            (uint32_t)engine().camera.width, (uint32_t)engine().camera.height,
            tile_offsets, flatten_ids, engine().fwd.macro_log2,
            dist_type, output_median, output_depth, score, engine().fwd.kernel_cut, wrap_x);
        renders = r; render_Ts = rTs; last_ids = lids; render_median = med; distortions = dist;
    } else if (engine_primitive_eval3d(primitive)) {
        auto fn = primitive == "2dgs" ? rasterize_to_pixels_2dgs_fwd
                  : output_normal     ? rasterize_to_pixels_3dgut_normal_fwd
                                      : rasterize_to_pixels_3dgut_fwd;
        auto [r, rTs, lids, dist, med] = fn(
            engine().cur_num_splats,
            in_splats, engine().fwd.splats_s, engine().fwd.gaussian_ids,
            engine().camera.viewmats, engine().camera.intrins,
            engine().camera.model_str,
        engine().camera.distortion_str, engine().camera.dist_coeffs,
            engine().fwd.aabb,
            (uint32_t)engine().camera.width, (uint32_t)engine().camera.height,
            tile_offsets, flatten_ids, engine().fwd.macro_log2,
            dist_type, output_median, output_depth, score);
        renders = r; render_Ts = rTs; last_ids = lids; render_median = med; distortions = dist;
    }

    engine().fwd.renders = renders;
    engine().fwd.rgb_fmt = PixelFormat::F32;
    engine().fwd.raw_rgb = std::get<0>(renders);
    engine().fwd.raw_rgb16 = DeviceTensor3D<float3>();
    engine().fwd.distortions = distortions;
    engine().fwd.dist_type = dist_type;
    engine().fwd.render_Ts = render_Ts;
    engine().fwd.render_median = render_median;
    engine().fwd.last_ids = last_ids;

    timing.reset();

    finish_render(ppisp_in_forward, ppisp_after_encode);

    // Results stay in pool — use engine_copy_render_to_host to fetch
}


void engine_debug_forward(
    BufferView<2> override_features_dc,
    int override_sh_degree,
    BufferView<4> out_rgb
) {
    if (std::get<0>(engine().fwd.renders).data_ptr() == nullptr)
        throw std::runtime_error("engine_debug_forward: forward_3dgs must be called first");

    // Swap in overrides (H->D copy for host tensor). Also temporarily disable
    // the background blend — debug renders should show the raw rendered RGB
    // (black where Ts > 0) rather than compositing over the trained skybox /
    // randomized noise.
    DeviceVector<float3> saved_dc = engine().world.features_dc;
    int  saved_sh = engine().sh_degree;
    bool saved_bg_enabled = engine().background.enabled;
    if (override_features_dc.data != nullptr)
        engine().world.features_dc = _hv_to_dv<float3>(PoolSlot::DebugFeaturesDc, override_features_dc);
    if (override_sh_degree >= 0)
        engine().sh_degree = override_sh_degree;
    engine().background.enabled = false;

    // A stochastic render's debug view averages in a channel of its own.
    if (engine().stochastic.last_frames > 0) {
        const auto& st = engine().stochastic;
        engine_arm_stochastic(st.arm_channel | (1 << 16), st.arm_key);
    }
    // Restore even when the forward throws: leaving the debug features_dc
    // swapped in would fail every subsequent training step (tensor size
    // mismatch) and kill the session over a bad debug render.
    try {
        forward_3dgs(engine().primitive, engine().sh_degree, engine().packed,
                     false, 0, false, engine().sb_active);

        // Copy rgb result D->H
        auto& rgb = std::get<0>(engine().fwd.renders);
        if (rgb.data_ptr() && out_rgb.data != nullptr) {
            backend::memcpy_sync(out_rgb.data, rgb.data_ptr(),
                       rgb.numel() * sizeof(float3), backend::MemcpyKind::DeviceToHost);
        }
    } catch (...) {
        engine().world.features_dc   = saved_dc;
        engine().sh_degree           = saved_sh;
        engine().background.enabled  = saved_bg_enabled;
        throw;
    }

    // Restore
    engine().world.features_dc   = saved_dc;
    engine().sh_degree           = saved_sh;
    engine().background.enabled  = saved_bg_enabled;
}
