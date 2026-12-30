// Engine fused training step: orchestrates set_camera + set_training + forward +
// loss/bwd + bilagrid forward/optim + ppisp forward/optim + splat optim + densify.

#include "engine/Engine.h"
#include "core/Camera.h"
#include "data/DataManager.h"

#include <algorithm>
#include <cmath>

#include <chrono>
#include "engine/EngineInternal.h"
#include "core/Env.h"
#include "config/InstantSchedule.h"
#include "engine/EngineCommon.h"
#include "engine/EngineState.h"
#include "shaders/screen_layout.h"

#include <cstdio>
#include <map>
#include <stdexcept>
#include <string>


// Folds this batch's screen gradients into the per-camera visit stats. Runs
// right after the backward, before the optimizer sorts the packed ids.
static void _visit_accumulate_camera_stats(const std::string& primitive) {
    auto& v = engine().visit;
    if (!v.enabled || v.cam_sum.data_ptr() == nullptr) return;
    const auto& cam_map = engine().bilagrid_cur_cam_indices;
    const int C = (int)engine().camera.num;
    if (cam_map.data_ptr() == nullptr || (int64_t)cam_map.size() < C) return;
    if (engine().fwd.v_splats_s.empty() || engine().fwd.v_splats_s[0].data_ptr() == nullptr)
        return;
    const int64_t N = engine().cur_num_splats;
    const bool packed = engine().packed;
    const int64_t n_isect = packed ? (int64_t)engine().fwd.camera_ids.size() : (int64_t)C * N;
    const bool gut = engine_primitive_eval3d(primitive);
    visit_camera_stats_zero_tensor(C, cam_map, v.cam_sum, v.cam_cnt);
    visit_camera_stats_tensor(
        n_isect, N, C, packed, engine().fwd.camera_ids, engine().fwd.gaussian_ids,
        engine().fwd.v_splats_s[0], gut ? SCRG_STRIDE : SCR2_STRIDE,
        gut ? SCRG_OPAC : SCR2_OPAC, engine().optim.visit_counters, cam_map,
        v.cam_sum, v.cam_cnt);
}


StepRender _engine_arm_step_forward(const EngineStepConfig& cfg,
                                    const std::string& primitive,
                                    bool image_stages) {
    const auto& w = cfg.loss.weights;
    const RenderOutputType pixel_type = engine_primitive_pixel_type(
        primitive,
        engine_loss_reads_render_normal(w, engine().gt.normal.data_ptr() != nullptr));
    StepRender render;
    render.normal = RenderOutput::has_normal(pixel_type);
    render.dist_type = engine_distortion_type(
        pixel_type, w[(int)LossWeightIndex::RgbDistReg],
        w[(int)LossWeightIndex::DepthDistReg],
        w[(int)LossWeightIndex::NormalDistReg]);
    // The rendered depth and its gradient are two full-resolution floats a
    // pixel; a step none of whose terms reads them leaves both out.
    engine().fwd.skip_depth_pending =
        !dist_any(render.dist_type) && engine().gt.depth.data_ptr() == nullptr &&
        engine().gt.normal.data_ptr() == nullptr &&
        w[(int)LossWeightIndex::MeanMedianDepthSup] == 0.0f &&
        w[(int)LossWeightIndex::MedianDepthNormalReg] == 0.0f &&
        w[(int)LossWeightIndex::MedianNormalSup] == 0.0f &&
        w[(int)LossWeightIndex::MedianRenderNormalReg] == 0.0f &&
        !(render.normal && w[(int)LossWeightIndex::NormalReg] != 0.0f) &&
        !engine_calib_warp_wants_depth();
    auto& pp = engine().ppisp;
    pp.cur_run_before_bilagrid = cfg.ppisp.run_before_bilagrid;
    pp.cur_run_before_color_space =
        cfg.ppisp.run_before_color_space && engine().color_space.splat_enabled;
    pp.forward_pending = image_stages && pp.enabled && pp.cur_run_before_color_space;
    // The fused appearance chain can also take PPISP after the encode, when
    // nothing stands between it and the encode.
    pp.forward_pending_after_encode =
        image_stages && pp.enabled && !pp.cur_run_before_color_space &&
        (pp.cur_run_before_bilagrid || !engine().bilagrid_rgb.enabled);
    engine().appearance.allow = cfg.loss.color_shift_reg_weight <= 0.0f;
    // The color-shift term reads the stages' images as float.
    engine().fwd.image_fmt_pending =
        cfg.optim.image_bits == 16 && engine().appearance.allow
            ? PixelFormat::F16 : PixelFormat::F32;
    engine().appearance.transient_pending =
        !engine().instant && image_stages && engine().fwd.image_fmt_pending == PixelFormat::F16 &&
        engine().bilagrid_rgb.enabled;
    engine().background.match_luma_pending = cfg.background.match_luminance;
    return render;
}

void _engine_step_image_stages(BufferView<1> cam_indices) {
    // PPISP already ran inside the forward in the before-color-space order,
    // and in the fused chain's after-encode one.
    const bool ppisp_fused = engine().appearance.fused &&
                             engine().appearance.params.ppisp != AppearancePpisp::Off;
    const bool ppisp_after = engine().ppisp.enabled &&
                             !engine().ppisp.cur_run_before_color_space &&
                             !ppisp_fused;
    const bool bg_enabled = engine().bilagrid_rgb.enabled ||
                            engine().bilagrid_depth.enabled ||
                            engine().bilagrid_normal.enabled;
    if (engine().ppisp.cur_run_before_bilagrid) {
        if (ppisp_after) engine_ppisp_forward(cam_indices);
        if (bg_enabled)  engine_bilagrid_forward(cam_indices);
    } else {
        // The per-stage PPISP reads the grid's output as float.
        if (ppisp_after) engine().fwd.image_fmt = PixelFormat::F32;
        if (bg_enabled)  engine_bilagrid_forward(cam_indices);
        if (ppisp_after) engine_ppisp_forward(cam_indices);
    }
}


// Forward + bilagrid/PPISP forward + loss + raster/proj backward only.
// No optimizer / densify. Used both as a per-sub-batch step in split mode
// and as the inner of the single-batch path. Returns the loss_dict from
// engine_compute_loss_backward; callers aggregate across sub-batches.
static std::map<std::string, float> _engine_step_fwd_bwd_only(
    int step, int max_steps,
    std::string primitive,
    int sh_degree,
    bool packed,
    BufferView<1> bilagrid_cam_indices,
    const EngineStepConfig& cfg
) {
    // Times the whole fwd+bwd for the binning search. Free: the loss values
    // this returns are read back from the device, so the call already ends on
    // a sync and the wall time here is the step's device time.
    const auto step_t0 = std::chrono::steady_clock::now();
    const double alloc_t0 = DevicePool::global().alloc_seconds();
    if (!engine().instant) {
        engine_bin_tile_claim();
        if (!cfg.optim.use_fused_proj_bwd_optim) engine_leave_fused_path();
    }
    engine().optim.use_fused_proj_bwd_optim = cfg.optim.use_fused_proj_bwd_optim;
    // Block-wise quantized gradient accumulation: only on the non-FPBO path
    // (FPBO already avoids fp32 grad buffers) and only when quantization is on.
    // Preserves split_batch via the projection-bwd kernel's requantize-accumulate.
    engine().grad.quantize_grad = !cfg.optim.use_fused_proj_bwd_optim &&
                                  (cfg.optim.quantization_level != 0);
    engine().grad.fp32_geometry = cfg.optim.keep_fp32_geometry_grad;

    _set_cur_cam_indices(bilagrid_cam_indices);
    if (!engine().instant) engine_max_weight_begin_step(step, max_steps, cfg.densify);

    // A tile the mask excludes entirely is read by no term of the loss, so it
    // is left out of the intersections; alpha supervision is the one term that
    // reads a masked pixel (docs/datasets.md, "Skipping masked tiles").

    // SS_NO_TILE_SKIP=1 renders every tile, to measure what the skip buys.
    static const bool no_tile_skip = [] {
        const char* v = spirula::env("NO_TILE_SKIP");
        return v && *v && v[0] != '0';
    }();
    const bool alpha_reads_masked = no_tile_skip ||
        cfg.loss.weights[(int)LossWeightIndex::AlphaSup] != 0.0f ||
        cfg.loss.weights[(int)LossWeightIndex::AlphaSupUnder] != 0.0f;
    const bool skip_tiles = !engine().instant && engine().gt.has_mask && engine().gt.alpha.data_ptr() != nullptr &&
        !alpha_reads_masked;
    if (skip_tiles) {
        const int macro_log2 = engine_bin_macro_log2();
        const int64_t per_image = intersect_tile_count(
            engine().camera.width, engine().camera.height, macro_log2);
        engine().fwd.tile_active.resize(PoolSlot::IsectTileActive,
                                        per_image * engine().camera.num);
        compute_tile_active(engine().gt.alpha, (int)engine().camera.num,
                            engine().camera.width, engine().camera.height,
                            macro_log2,
                            engine().fwd.tile_active.data_ptr());
        // SS_TILE_SKIP_LOG=1: what the mask actually saves, in English like
        // the other deep diagnostics.
        static const bool log_skip = [] {
            const char* v = spirula::env("TILE_SKIP_LOG");
            return v && *v;
        }();
        if (log_skip) {
            const int64_t n = per_image * engine().camera.num;
            std::vector<int32_t> h((size_t)n);
            backend::memcpy_sync(h.data(), engine().fwd.tile_active.data_ptr(),
                                 (size_t)n * sizeof(int32_t),
                                 backend::MemcpyKind::DeviceToHost);
            int64_t live = 0;
            for (int64_t i = 0; i < n; ++i) live += h[(size_t)i] ? 1 : 0;
            const int64_t total = n;
            std::fprintf(stderr, "[tile-skip] %lld / %lld tiles live (%.1f%% skipped)\n",
                         (long long)live, (long long)total,
                         100.0 * (double)(total - live) / (double)std::max<int64_t>(total, 1));
        }
    } else {
        engine().fwd.tile_active = DeviceVector<int32_t>();
    }
    const StepRender render =
        _engine_arm_step_forward(cfg, primitive, /*image_stages=*/true);
    engine().fwd.score_pending = cfg.loss.learned_score;
    engine().learned_score.power = cfg.loss.loss_map_power * cfg.densify.score_power;

    engine().fwd.kernel_cut = cfg.loss.raster_kernel_cut;
    {
        SplatStageTimer stage_timer;
        auto& e = engine();
        if (e.instant) {
            const auto& w = cfg.loss.weights;
            static const bool reference_geometry = [] {
                const char* v = spirula::env("INSTANTGS_REFERENCE_GEOMETRY");
                return v && *v && v[0] != '0';
            }();
            const bool alpha = e.background.enabled || w[(int)LossWeightIndex::AlphaReg] != 0.f ||
                (e.gt.has_mask && alpha_reads_masked);
            const bool auxiliary = (reference_geometry && (alpha || !e.fwd.skip_depth_pending)) ||
                dist_any(render.dist_type) || render.normal ||
                cfg.pca_reg.rendered_means_only || w[(int)LossWeightIndex::MeanMedianDepthSup] ||
                w[(int)LossWeightIndex::MedianDepthNormalReg] || w[(int)LossWeightIndex::MedianNormalSup] ||
                w[(int)LossWeightIndex::MedianRenderNormalReg];
            if (!e.instant_pass_index)
                e.prepare_instant_pass(auxiliary, sh_degree, e.instant_pass_weight < 1.f);
            e.fwd.instant_frame = e.instant->forward(step, sh_degree, e.gt.rgb.data, e.gt.rgb.elem_size,
                !auxiliary && !e.fwd.skip_depth_pending, !auxiliary && alpha,
                auxiliary ? nullptr : e.instant_world().sh);
            // A fused batch skips raster backward, so drop any views into a previous geometry pass.
            if (!auxiliary && !e.optim.skip_grad_zero) e.grad = {};
            e.optim.use_fused_proj_bwd_optim = !auxiliary;
            e.grad.quantize_grad = false;
            if (auxiliary) engine_bin_tile_claim();
        }
        forward_3dgs(primitive, sh_degree, packed, /*output_median=*/false,
                     (int)render.dist_type, render.normal);
    }
    _engine_step_image_stages(bilagrid_cam_indices);
    _engine_calib_warp_before_loss(step, skip_tiles);

    if (!engine().instant) engine_prepare_projective_depth(cfg.optim);
    int perceptual = cfg.loss.perceptual_loss;
    if (engine().instant && perceptual == (int)PerceptualLoss::SsimBlurTolerant) {
        static const bool staged = [] {
            const auto* v = spirula::env("INSTANTGS_STAGED_SSIM");
            return !v || v[0] != '0';
        }();
        if (staged && spirula::InstantSchedule::use_ssim3(step, max_steps))
            perceptual = (int)PerceptualLoss::InstantSsim3;
    }
    auto losses = engine_compute_loss_backward(
        cfg.loss.weights, cfg.loss.w_ssim, perceptual,
        cfg.loss.num_loss_scales, cfg.loss.loss_scale_min_pixels,
        cfg.loss.compute_loss_map,
        cfg.loss.loss_map_mode,
        cfg.loss.robust_edge_aware_quantile,
        cfg.loss.nms_falloff,
        cfg.loss.loss_map_normalize,
        cfg.loss.loss_map_clip_quantile,
        cfg.loss.loss_map_power,
        cfg.loss.loss_map_accum_mode,
        cfg.loss.saturation_threshold,
        cfg.loss.overexposure_reg_weight,
        cfg.loss.color_shift_reg_weight,
        cfg.loss.color_shift_reg_beta,
        cfg.loss.segment_and_ignore_mask);
    _engine_calib_warp_restore_gt();
    engine().fwd.kernel_cut = 0.0f;
    // Less the allocator's time: a buffer growing under a finer trial is not
    // what that bin size costs, and counted against it the search flips.
    if (engine().instant) return losses;
    engine_bin_tile_observe(
        std::chrono::duration<double>(std::chrono::steady_clock::now() - step_t0).count() -
        (DevicePool::global().alloc_seconds() - alloc_t0));
    _visit_accumulate_camera_stats(primitive);
    return losses;
}


// Splat / background / bilagrid / PPISP optimizer steps + densify. Consumes
// whatever is in the per-splat grad accumulators (with engine().optim.grad_scale
// applied inside the splat Adam kernel) and the per-camera bilagrid/PPISP grad
// buffers (filled by their backward hooks during the sub-batch loop). Returns
// the loss_dict augmented with TV / PPISP reg readouts and density counts.
static void _engine_step_optim_and_densify(
    int step, int max_steps,
    const EngineStepConfig& cfg,
    std::map<std::string, float>& loss_dict
) {
    const int before = (int)engine().cur_num_splats;
    engine_pca_reg_step(step, cfg.pca_reg, loss_dict);
    {
        SplatStageTimer stage_timer;
        auto& e = engine();
        if (e.instant) {
            const auto& aux = e.pca_reg;
            const auto& o = cfg.optim;
            auto ptr = [](auto& buf) { return reinterpret_cast<float*>(buf.data_ptr()); };
            auto& g = e.grad;
            spirula::InstantWorld gradients{ptr(g.means), ptr(g.quats), ptr(g.scales),
                ptr(g.opacities), ptr(g.features_dc), ptr(g.features_sh)};
            if (!gradients.xyz) {
                gradients.xyz = ptr(e.pca_reg.v_means);
                gradients.quats = ptr(e.pca_reg.v_quats);
                gradients.scales = ptr(e.pca_reg.v_scales);
            }
            if (step+1 == max_steps) e.allocate_instant_snapshot();
            e.cur_num_splats = e.instant->update(gradients, aux.v_opacities.data_ptr(),
                {o.mcmc_opacity_reg_weight, o.mcmc_scale_reg_weight, o.max_gauss_ratio,
                 o.scale_regularization_weight, o.erank_reg_weight, o.erank_reg_weight_s3,
                 o.quat_norm_reg_weight, o.dc_reg_weight, o.sh_reg_weight,
                 o.lr_means, o.use_scale_agnostic_mean,
                 !e.optim.use_fused_proj_bwd_optim ? e.optim.radii.data_ptr() : nullptr,
                 o.lr_scales, o.lr_quats, o.lr_opacities}, e.instant_world());
            DevicePool::global().set_splat_counts(e.cur_num_splats, e.max_num_splats);
            ++e.stochastic.revision;
            if (e.instant->topology_changed()) ++e.pca_reg.splat_epoch;
            loss_dict["instantgs"] = 1;
        } else engine_optim_step(step, cfg.optim);
    }
    engine().pca_reg.v_means = DeviceVector<float3>();
    engine().pca_reg.v_quats = DeviceVector<float4>();
    engine().pca_reg.v_scales = DeviceVector<float3>();
    engine().pca_reg.v_opacities = DeviceVector<float>();

    if (engine().background.enabled) {
        engine_background_optim_step(step, cfg.background);
    }

    if (engine().bilagrid_rgb.enabled || engine().bilagrid_depth.enabled ||
        engine().bilagrid_normal.enabled) {
        engine_bilagrid_optim_step(step, cfg.bilagrid);

        // The optimizer applies TV every step. This second all-camera pass only updates the display.
        const bool refresh_tv = !engine().instant || step % 8 == 0;
        float* tv_buf = nullptr;
        if (refresh_tv) {
            tv_buf = DevicePool::global().acquire<float>(PoolSlot::EngBgTvReadout, 3);
            _engine_bilagrid_tv_into(tv_buf);
        }
        static AsyncReadout<float> tv_readout(3);
        const float* h_tv = tv_readout.read_previous();
        if (h_tv) {
            if (engine().bilagrid_rgb.enabled)    loss_dict["bilagrid_tv"]        = h_tv[0];
            if (engine().bilagrid_depth.enabled)  loss_dict["bilagrid_depth_tv"]  = h_tv[1];
            if (engine().bilagrid_normal.enabled) loss_dict["bilagrid_normal_tv"] = h_tv[2];
        }
        if (refresh_tv) tv_readout.issue(tv_buf);
    }

    if (engine().ppisp.enabled) {
        engine_ppisp_optim_step(step, cfg.ppisp);

        float* losses_buf = _engine_ppisp_reg_loss_into(cfg.ppisp.reg_weights,
                                                       /*compute_grad=*/false);
        static AsyncReadout<float> ppisp_reg_readout((int)PPISPRegLossIndex::length);
        const float* h_losses = ppisp_reg_readout.read_previous();
        if (h_losses) {
            loss_dict["ppisp_reg_exposure_mean"]   = h_losses[(int)PPISPRegLossIndex::ExposureMean];
            loss_dict["ppisp_reg_vig_center"]      = h_losses[(int)PPISPRegLossIndex::VignettingCenter];
            loss_dict["ppisp_reg_vig_non_pos"]     = h_losses[(int)PPISPRegLossIndex::VignettingNonPositivity];
            loss_dict["ppisp_reg_vig_channel_var"] = h_losses[(int)PPISPRegLossIndex::VignettingChannelVariance];
            loss_dict["ppisp_reg_color_mean"]      = h_losses[(int)PPISPRegLossIndex::ColorMean];
            loss_dict["ppisp_reg_crf_channel_var"] = h_losses[(int)PPISPRegLossIndex::CRFChannelVariance];
        }
        ppisp_reg_readout.issue(losses_buf);
    }

    int num_added = 0;
    {
        SplatStageTimer stage_timer;
        num_added = engine().instant ? (int)engine().cur_num_splats - before : engine_densify_step(step, max_steps, cfg.densify);
    }
    engine().fwd.accum_weight = DeviceVector<float>();
    engine().fwd.accum_mode = DensifyAccumMode::None;

    loss_dict["num_added"] = (float)num_added;
    if (!engine().instant && densify_grows_at(cfg.densify, step, max_steps)) {
        loss_dict["num_dead"]      = (float)engine().optim.last_num_dead;
        loss_dict["num_relocated"] = (float)engine().optim.last_num_relocated;
    }
    loss_dict["cur_num_splats"] = (float)engine().cur_num_splats;
    loss_dict["max_num_splats"] = (float)engine().max_num_splats;
}


// Inner training step: everything from "data is now in engine().gt + camera
// table" through optim + densify. Both engine_train_step (caller stages GT
// via set_training_data) and engine_train_step_warped (caller stages GT via
// set_training_data_warped) call this.
std::map<std::string, float> _engine_train_step_after_setup(
    int step, int max_steps,
    std::string primitive,
    int sh_degree,
    bool packed,
    BufferView<1> bilagrid_cam_indices,
    const EngineStepConfig& cfg
) {
    // Viewer: capture thumbnails of the GT for any new post-camera ids in
    // this batch. No-op when the viewer hasn't been initialized or the
    // host counter is already drained (all cams cached). Must run AFTER
    // _set_cur_cam_indices uploads the device indices and AFTER
    // engine().gt.rgb has been populated by set_training_data{,_warped}
    // (called by the public engine_train_step{,_warped} before us). The
    // sub-batched fwd/bwd helper re-uploads cam_indices per sub-batch, so
    // we run this once here (with the FULL batch indices) before that
    // happens.
    _set_cur_cam_indices(bilagrid_cam_indices);
    engine_viewer_capture_thumbnails(bilagrid_cam_indices);

    engine().fwd.accum_weight = DeviceVector<float>();
    engine().fwd.accum_mode = DensifyAccumMode::None;

    if (engine().background.enabled) {
        engine_set_background_step_params(cfg.background.seed,
                                          cfg.background.randomize_weight,
                                          cfg.loss.num_loss_scales,
                                          cfg.loss.loss_scale_min_pixels);
    }

    auto loss_dict = _engine_step_fwd_bwd_only(
        step, max_steps, std::move(primitive), sh_degree, packed,
        bilagrid_cam_indices, cfg);

    _engine_step_optim_and_densify(step, max_steps, cfg, loss_dict);
    return loss_dict;
}


// Keeps every pass's bilagrid gradient for the step's one optimizer step.
struct BilagridRowsScope {
    explicit BilagridRowsScope(int64_t total) { _engine_bilagrid_step_rows(total); }
    ~BilagridRowsScope() { _engine_bilagrid_step_rows(0); }
};

std::map<std::string,float> _engine_instant_batch(
    int step, int max_steps, const std::string& primitive, int sh_degree, bool packed,
    const DecodedBatch& b, BufferView<1> indices, const EngineStepConfig& cfg) {
    auto& e = engine();
    const int total = int(b.num);
    const int limit = std::min(e.instant_pass_limit,
        spirula::InstantSchedule::projection_batch_limit(int(e.cur_num_splats)));
    const auto model = camera_model_to_string(b.model);
    const auto distortion = camera_distortion_to_string(b.distortion);
    const auto prepare = [&](int off, int count) {
        static_assert(kCameraDistortionParams == 8);
        float prism[8 * kCameraDistortionParams]{};
        const float* lens = nullptr;
        if (b.model == CameraModelType::FISHEYE) {
            lens = b.dist_coeffs.data() + off * kCameraDistortionParams;
            if (b.distortion == CameraDistortionType::OpenCV) {
                for (int j = 0; j < count * kCameraDistortionParams; j += kCameraDistortionParams) {
                    prism[j] = lens[j];
                    prism[j+1] = lens[j+1];
                    prism[j+4] = lens[j+2];
                    prism[j+5] = lens[j+3];
                }
                lens = prism;
            }
        }
        e.instant->cameras(count, int(b.width), int(b.height),
                           b.viewmats.data() + 16*off, b.intrins.data() + 4*off, lens);
        e.instant->views(static_cast<const int32_t*>(indices.data) + off,
                         off < 32 ? b.precompute_maps >> off : 0,
                         off < 32 ? b.release_maps >> off : 0, off, total);
    };
    if (total <= limit) {
        prepare(0, total);
        static_assert(kCameraDistortionParams == 8);
        if (!e.color_space.image_enabled && b.dist_coeffs.size() == size_t(total)*8 && !b.depth_view.data && !b.normal_view.data && !b.mask_view.data &&
            b.rgb_view.data && b.rgb_view.elem_size == 1 && b.rgb_view.shape[0] == total &&
            b.rgb_view.shape[1] == b.height && b.rgb_view.shape[2] == b.width && b.rgb_view.shape[3] == 3) {
            auto* dst = DevicePool::global().acquire<uint8_t>(PoolSlot::GtRgb, b.rgb_view.numel());
            auto* cam = DevicePool::global().acquire<float>(PoolSlot::CamViewmats, 29*total);
            if (e.instant->stage_rgb(static_cast<const uint8_t*>(b.rgb_view.data), dst, b.viewmats.data(),
                                     b.intrins.data(), b.dist_coeffs.data(), cam)) {
                auto vm = b.viewmats_view;
                auto intr = b.intrins_view, dist = b.dist_coeffs_view;
                vm.data = cam;
                intr.data = cam+16*total;
                dist.data = cam+20*total;
                indices.data = cam+28*total;
                set_camera_params(int(b.width), int(b.height), model, distortion, vm, intr, dist);
                e.gt = {};
                e.gt.rgb = b.rgb_view;
                e.gt.rgb.data = dst;
                e.gt.has_gt = true;
                return _engine_train_step_after_setup(step, max_steps, primitive, sh_degree, packed, indices, cfg);
            }
        }
        return engine_train_step(step, max_steps, primitive, sh_degree, packed, int(b.width), int(b.height),
            model, distortion, b.viewmats_view, b.intrins_view, b.dist_coeffs_view,
            b.rgb_view, b.depth_view, b.normal_view, b.mask_view, indices, cfg);
    }

    BilagridRowsScope rows(total);
    // Stage the camera table once. All passes are ordered on the same stream.
    const auto views = _on_device(PoolSlot::CamViewmats, b.viewmats_view);
    const auto intrinsics = _on_device(PoolSlot::CamIntrins, b.intrins_view);
    const auto coeffs = _on_device(PoolSlot::CamDistCoeffs, b.dist_coeffs_view);
    const auto ids = _on_device(PoolSlot::EngBgCamIndices, indices);
    const size_t row_bytes = (b.rgb_view.bytes() + b.mask_view.bytes()) / total;
    const bool direct = b.rgb_view.data && b.rgb_view.elem_size == 1 && b.rgb_view.shape[0] == total &&
        (!b.mask_view.data || (b.mask_view.shape[0] == total && b.mask_view.elem_size == 1)) &&
        !b.depth_view.data && !b.normal_view.data && !e.color_space.image_enabled &&
        !_is_device_ptr(b.rgb_view.data) && row_bytes;
    const int group = direct ? std::max(1, int((8u<<20) / (row_bytes*limit))) * limit : 0;
    BufferView<4> rgb, mask;
    if (e.background.enabled)
        engine_set_background_step_params(cfg.background.seed, cfg.background.randomize_weight,
                                          cfg.loss.num_loss_scales, cfg.loss.loss_scale_min_pixels);
    e.fwd.accum_weight = DeviceVector<float>();
    e.fwd.accum_mode = DensifyAccumMode::None;
    std::map<std::string,float> losses;
    for (int off = 0; off < total; off += limit) {
        const int count = std::min(total - off, limit);
        prepare(off, count);
        auto slice = [=](auto v) { return _slice_rows(v, off, count); };
        auto cams = slice(ids);
        set_camera_params(int(b.width), int(b.height), model, distortion,
                          slice(views), slice(intrinsics), slice(coeffs));
        if (direct) {
            if (off % group == 0) {
                const int n = std::min(group, total - off);
                rgb = _on_device(PoolSlot::GtRgb, _slice_rows(b.rgb_view, off, n));
                mask = _on_device(PoolSlot::GtAlpha, _slice_rows(b.mask_view, off, n));
            }
            e.gt = {};
            e.gt.rgb = _slice_rows(rgb, off % group, count);
            if (mask.data) e.gt.alpha = DeviceTensor3D<uint8_t>(_slice_rows(mask, off % group, count));
            e.gt.has_gt = true;
            e.gt.has_mask = mask.data != nullptr;
        } else {
            set_training_data(slice(b.rgb_view), slice(b.depth_view), slice(b.normal_view),
                              slice(b.mask_view), cfg.loss.input_depth_is_ray_depth);
        }
        _set_cur_cam_indices(cams);
        _engine_bilagrid_pass_rows(off, slice(indices));
        engine_viewer_capture_thumbnails(slice(indices));
        e.optim.skip_grad_zero = off != 0;
        e.instant_pass_index = off / limit;
        e.instant_pass_weight = float(count) / total;
        auto part = _engine_step_fwd_bwd_only(step, max_steps, primitive, sh_degree, packed, cams, cfg);
        for (const auto& [name, value] : part)
            losses[name] += e.instant_pass_weight * (name == "psnr" ? std::pow(10.f, -.1f*value) : value);
        if (off + count < total) e.instant->accumulate();
    }
    if (losses.count("psnr")) losses["psnr"] = -10.f * std::log10(std::max(losses["psnr"], 1e-12f));
    e.optim.skip_grad_zero = false;
    e.instant_pass_index = 0;
    e.instant_pass_weight = 1.f;
    _engine_step_optim_and_densify(step, max_steps, cfg, losses);
    return losses;
}

// The mode this step's raster backward will use -- None when nothing asked
// for a loss map, so the accumulator stays one lane wide.
static DensifyAccumMode _step_accum_mode(const EngineStepConfig& cfg) {
    return cfg.loss.compute_loss_map ? (DensifyAccumMode)cfg.loss.loss_map_accum_mode
                                     : DensifyAccumMode::None;
}

// Fold one sub-batch's raster-bwd accum_weight into `dst` exactly as the
// unsplit kernel folds a batch's cameras: Max reduces with atomicMax, Sum and
// Avg with atomicAdd (Avg over both planar lanes, divided later).
static void _fold_accum_weight(DeviceVector<float>& dst, int64_t num_splats) {
    if (engine().fwd.accum_weight.data_ptr() == nullptr) return;
    StepTimingScope timing(StepPart::Densify, StepScale::Splats);
    const DensifyAccumMode mode = engine().fwd.accum_mode;
    const int64_t n = num_splats * accum_lanes(mode);
    if (mode == DensifyAccumMode::Max)
        float_max_into(dst, engine().fwd.accum_weight, n);
    else
        float_add_into(dst, engine().fwd.accum_weight, n);
}


// Sub-batched (one-camera-per-sub-batch) train step. Pre-conditions:
//   * !cfg.optim.use_fused_proj_bwd_optim   (FPBO path is incompatible)
//   * !cfg.optim.use_color_trust_region     (TR kernels not yet threaded)
//   * non-warped entry path                 (warped path handled separately)
//
// Stages GT + camera state for one camera per iteration, runs the full
// forward + loss + raster/proj backward chain, atomic-adds into the
// per-splat grad accumulators, then runs a SINGLE optimizer + densify pass
// at the end. The splat Adam kernel reads grad_scale = 1/B from engine
// state so per-image grad magnitude vs regularization weight stays
// batch-size invariant.

static std::map<std::string, float> _engine_train_step_split_one_per_camera(
    int step, int max_steps,
    std::string primitive,
    int sh_degree,
    bool packed,
    int width, int height, std::string camera_model, std::string distortion,
    BufferView<3> viewmats,      // [B, 4, 4]
    BufferView<2> intrins,       // [B, 4]
    BufferView<2> dist_coeffs,   // [B, K]
    BufferView<4> gt_rgb,        // [B, H, W, 3] or null
    BufferView<4> gt_depth,      // [B, Hd, Wd, 1] or null
    BufferView<4> gt_normal,     // [B, Hn, Wn, 3] or null
    BufferView<4> gt_alpha,      // [B, Hm, Wm, 1] or null (mask)
    BufferView<1> bilagrid_cam_indices, // [B] int32 or null
    const EngineStepConfig& cfg
) {
    if (cfg.optim.use_fused_proj_bwd_optim) {
        throw std::runtime_error(
            "split_batch is not compatible with "
            "use_fused_proj_bwd_optim (FPBO folds grad into the optim "
            "kernel; would need a separate non-fused-proj-bwd path).");
    }

    int64_t B = viewmats.shape[0];
    if (B <= 0)
        throw std::runtime_error("split_batch: zero cameras in batch");

    // Single-camera batch -> no point splitting; fall through to the
    // standard path with grad_scale = 1.
    if (B == 1) {
        set_camera_params(width, height, camera_model, distortion,
                          viewmats, intrins, dist_coeffs);
        set_training_data(gt_rgb, gt_depth, gt_normal, gt_alpha,
                          cfg.loss.input_depth_is_ray_depth);
        return _engine_train_step_after_setup(
            step, max_steps, std::move(primitive), sh_degree, packed,
            bilagrid_cam_indices, cfg);
    }

    // Background per-iter params are set once for the full step (the
    // background blend reads them per-camera inside the forward kernel).
    if (engine().background.enabled) {
        engine_set_background_step_params(cfg.background.seed,
                                          cfg.background.randomize_weight,
                                          cfg.loss.num_loss_scales,
                                          cfg.loss.loss_scale_min_pixels);
    }

    // color_shift_reg EMA: the per-call decay is beta. In single-batch mode
    // that decay is applied ONCE per train step. In sub-batched mode the
    // hook is called B times per step, so to keep the effective per-step
    // decay identical, we apply beta^(1/B) inside each sub-batch. The
    // composition beta_sub^B = beta gives the same end-of-step EMA value
    // (modulo intra-step ordering which is FP-non-associative). This rebinds
    // through the local cfg copy below; the caller's cfg is untouched.
    EngineStepConfig cfg_sub = cfg;
    const float beta_orig = cfg.loss.color_shift_reg_beta;
    if (beta_orig > 0.0f && beta_orig < 1.0f) {
        cfg_sub.loss.color_shift_reg_beta = powf(beta_orig, 1.0f / (float)B);
    }

    // The raster_bwd pool buffer ("raster_bwd.accum_weight") is zeroed and
    // overwritten on every call, so engine().fwd.accum_weight would otherwise
    // carry only the LAST sub-batch. Folded here, then re-pointed for densify.
    int64_t N_splats = engine().cur_num_splats;
    DeviceVector<float> accum_weight_sum;
    accum_weight_sum.resize(PoolSlot::EngSubbatchAccumWeightSum,
                            N_splats * accum_lanes(_step_accum_mode(cfg)));
    accum_weight_sum.zero();
    // Drop the previous step's re-pointed view (set below for densify): when
    // this step's raster bwd doesn't produce accum_weight (e.g. score_blend_
    // world_grad == 1), the stale view would otherwise pass the null check in
    // the loop and dangle once the pool moves (densify growth, viewer render).
    engine().fwd.accum_weight = DeviceVector<float>();
    engine().fwd.accum_mode = DensifyAccumMode::None;

    std::map<std::string, float> agg;
    BilagridRowsScope bilagrid_rows(B);

    for (int64_t k = 0; k < B; ++k) {
        // First sub-batch: zero grad. Subsequent: skip the zero so atomic
        // adds accumulate across sub-batches.
        engine().optim.skip_grad_zero = (k > 0);

        auto vmt_k = _slice_rows(viewmats,    k);
        auto itr_k = _slice_rows(intrins,     k);
        auto dst_k = _slice_rows(dist_coeffs, k);
        auto rgb_k = _slice_rows(gt_rgb,      k);
        auto dep_k = _slice_rows(gt_depth,    k);
        auto nrm_k = _slice_rows(gt_normal,   k);
        auto aph_k = _slice_rows(gt_alpha,    k);
        auto bgi_k = _slice_rows(bilagrid_cam_indices, k);

        set_camera_params(width, height, camera_model, distortion, vmt_k, itr_k, dst_k);
        set_training_data(rgb_k, dep_k, nrm_k, aph_k,
                          cfg.loss.input_depth_is_ray_depth);

        // Thumbnails: capture per-sub-batch with the sliced cam index. The
        // viewer host counter naturally throttles re-captures, so doing this
        // B times per step is safe (and matches the unsplit behavior of
        // capturing once over all cams in the batch).
        _set_cur_cam_indices(bgi_k);
        _engine_bilagrid_pass_rows(k, bgi_k);
        engine_viewer_capture_thumbnails(bgi_k);

        auto ld = _engine_step_fwd_bwd_only(
            step, max_steps, primitive, sh_degree, packed, bgi_k, cfg_sub);

        // Accumulate per-sub-batch accum_weight (per-splat densification
        // score from raster_bwd). engine().fwd.accum_weight points at the
        // raster_bwd pool buffer for this sub-batch; we sum it into our
        // persistent buffer before raster_bwd overwrites it next iter.
        if (engine().fwd.accum_weight.data_ptr() != nullptr) {
            _fold_accum_weight(accum_weight_sum, N_splats);
        }

        // Aggregate loss values across sub-batches as a mean.
        if (k == 0) {
            agg = std::move(ld);
        } else {
            for (auto& [key, val] : ld) {
                auto it = agg.find(key);
                if (it == agg.end()) agg.emplace(key, val);
                else                 it->second += val;
            }
        }
    }
    for (auto& [key, val] : agg) val /= (float)B;

    // Reduced across sub-batches the way the unsplit raster_bwd reduces the
    // cameras of one launch: atomicMax, not a sum.
    engine().fwd.accum_weight = accum_weight_sum;

    // Single end-of-step optim + densify pass. The splat Adam kernels read
    // grad_scale from engine state and divide the data gradient by B before
    // adding regularization terms; the fused zero_grad side effect leaves
    // the per-splat grad buffers at 0 for the next train step.
    engine().optim.skip_grad_zero      = false;
    engine().optim.grad_scale          = 1.0f / (float)B;
    engine().optim.zero_grad_in_optim  = true;

    _engine_step_optim_and_densify(step, max_steps, cfg, agg);

    // Reset back to single-batch defaults so any non-split train step that
    // follows behaves exactly as before. (engine_optim_step reads these
    // each call, so a stale 1/B here would silently corrupt a follow-up
    // single-batch step.)
    engine().optim.grad_scale         = 1.0f;
    engine().optim.zero_grad_in_optim = false;

    return agg;
}


// Heterogeneous (mixed-resolution) training step. Generalizes the one-camera-
// per-sub-batch split above to an OUTER loop over sub-batches of differing
// (W, H, model): each camera of each sub-batch runs the full fwd + loss +
// raster/proj backward and atomic-adds into the per-splat grad accumulators,
// then a SINGLE optim + densify pass applies grad_scale = 1 / (total cameras).
// This is how cross-group-packed steps (many small resolution groups) are
// consumed. Non-warp only; the DataManager never packs K > 1 groups together.
std::map<std::string, float> engine_train_step_hetero(
    int step, int max_steps,
    std::string primitive,
    int sh_degree,
    bool packed,
    const std::vector<HeteroSubBatch>& subs,
    const EngineStepConfig& cfg
) {
    if (cfg.optim.use_fused_proj_bwd_optim) {
        throw std::runtime_error(
            "engine_train_step_hetero requires the non-fused (split_batch) "
            "path; FPBO folds grads into the optim kernel and cannot span "
            "mixed-resolution sub-batches. Keep split_batch enabled.");
    }
    if (subs.empty())
        throw std::runtime_error("engine_train_step_hetero: empty step");

    // Total cameras across all sub-batches drives grad normalization + the
    // per-call color_shift EMA decay.
    int64_t total_cams = 0;
    for (const auto& s : subs) {
        int64_t nb = s.viewmats.shape[0];
        if (nb <= 0)
            throw std::runtime_error("engine_train_step_hetero: empty sub-batch");
        total_cams += nb;
    }

    if (engine().background.enabled) {
        engine_set_background_step_params(cfg.background.seed,
                                          cfg.background.randomize_weight,
                                          cfg.loss.num_loss_scales,
                                          cfg.loss.loss_scale_min_pixels);
    }

    // color_shift_reg EMA: the hook runs once per fwd/bwd, i.e. total_cams
    // times per step, so use beta^(1/total_cams) to preserve the end-of-step
    // EMA value (matching the single-batch and split-per-camera paths).
    EngineStepConfig cfg_sub = cfg;
    const float beta_orig = cfg.loss.color_shift_reg_beta;
    if (beta_orig > 0.0f && beta_orig < 1.0f) {
        cfg_sub.loss.color_shift_reg_beta = powf(beta_orig, 1.0f / (float)total_cams);
    }

    int64_t N_splats = engine().cur_num_splats;
    DeviceVector<float> accum_weight_sum;
    accum_weight_sum.resize(PoolSlot::EngSubbatchAccumWeightSum,
                            N_splats * accum_lanes(_step_accum_mode(cfg)));
    accum_weight_sum.zero();
    // Drop the previous step's re-pointed view (see per-sub-batch path).
    engine().fwd.accum_weight = DeviceVector<float>();
    engine().fwd.accum_mode = DensifyAccumMode::None;

    std::map<std::string, float> agg;
    int64_t kcam = 0;   // global camera index across the whole step
    BilagridRowsScope bilagrid_rows(total_cams);

    for (const auto& s : subs) {
        int64_t nb = s.viewmats.shape[0];
        for (int64_t c = 0; c < nb; ++c) {
            // Zero grads + radii only on the VERY FIRST camera of the step;
            // every subsequent camera (any sub-batch) atomic-adds into them.
            engine().optim.skip_grad_zero = (kcam > 0);

            auto vmt_c = _slice_rows(s.viewmats,    c);
            auto itr_c = _slice_rows(s.intrins,     c);
            auto dst_c = _slice_rows(s.dist_coeffs, c);
            auto rgb_c = _slice_rows(s.gt_rgb,      c);
            auto dep_c = _slice_rows(s.gt_depth,    c);
            auto nrm_c = _slice_rows(s.gt_normal,   c);
            auto aph_c = _slice_rows(s.gt_alpha,    c);
            auto bgi_c = _slice_rows(s.bilagrid_cam_indices, c);

            set_camera_params(s.width, s.height, s.camera_model, s.distortion,
                              vmt_c, itr_c, dst_c);
            set_training_data(rgb_c, dep_c, nrm_c, aph_c,
                              cfg.loss.input_depth_is_ray_depth);

            _set_cur_cam_indices(bgi_c);
            _engine_bilagrid_pass_rows(kcam, bgi_c);
            engine_viewer_capture_thumbnails(bgi_c);

            auto ld = _engine_step_fwd_bwd_only(
                step, max_steps, primitive, sh_degree, packed, bgi_c, cfg_sub);

            if (engine().fwd.accum_weight.data_ptr() != nullptr) {
                _fold_accum_weight(accum_weight_sum, N_splats);
            }

            if (kcam == 0) {
                agg = std::move(ld);
            } else {
                for (auto& [key, val] : ld) {
                    auto it = agg.find(key);
                    if (it == agg.end()) agg.emplace(key, val);
                    else                 it->second += val;
                }
            }
            ++kcam;
        }
    }
    for (auto& [key, val] : agg) val /= (float)total_cams;

    // Densify sees the per-splat score maxed across every camera of the step.
    engine().fwd.accum_weight = accum_weight_sum;

    engine().optim.skip_grad_zero      = false;
    engine().optim.grad_scale          = 1.0f / (float)total_cams;
    engine().optim.zero_grad_in_optim  = true;

    _engine_step_optim_and_densify(step, max_steps, cfg, agg);

    // Restore single-batch defaults for any follow-up non-split step.
    engine().optim.grad_scale         = 1.0f;
    engine().optim.zero_grad_in_optim = false;

    return agg;
}


// Standard (non-warp) public entry: stage camera + GT then run the inner step.
std::map<std::string, float> engine_train_step(
    int step, int max_steps,
    std::string primitive,
    int sh_degree,
    bool packed,
    int width, int height, std::string camera_model, std::string distortion,
    BufferView<3> viewmats,
    BufferView<2> intrins,
    BufferView<2> dist_coeffs,
    BufferView<4> gt_rgb,
    BufferView<4> gt_depth,
    BufferView<4> gt_normal,
    BufferView<4> gt_alpha,
    BufferView<1> bilagrid_cam_indices,
    const EngineStepConfig& cfg
) {
    if (cfg.optim.split_batch) {
        return _engine_train_step_split_one_per_camera(
            step, max_steps, std::move(primitive), sh_degree, packed,
            width, height, std::move(camera_model), std::move(distortion),
            viewmats, intrins, dist_coeffs,
            gt_rgb, gt_depth, gt_normal, gt_alpha,
            bilagrid_cam_indices, cfg);
    }
    set_camera_params(width, height, camera_model, distortion, viewmats, intrins, dist_coeffs);
    set_training_data(gt_rgb, gt_depth, gt_normal, gt_alpha,
                      cfg.loss.input_depth_is_ray_depth);
    return _engine_train_step_after_setup(
        step, max_steps, std::move(primitive), sh_degree, packed,
        bilagrid_cam_indices, cfg);
}


// Warped split dispatcher: one pass per (input image, run of equal-size
// faces). A pass normalizes by 1/(cameras*H*W) and grad_scale = 1/passes puts
// that back, so passes weigh equally -- pixels, not faces, for unequal faces.
static std::map<std::string, float> _engine_train_step_split_warped(
    int step, int max_steps,
    std::string primitive, int sh_degree, bool packed,
    int out_W, int out_H,
    BufferView<3> post_viewmats,
    BufferView<2> post_intrins,
    BufferView<2> post_dist_coeffs,
    std::string input_camera_model,
    std::string input_distortion,
    int B_in, int in_H, int in_W,
    int K,
    BufferView<2> input_intrins,
    BufferView<2> input_dist_coeffs,
    BufferView<1> input_source_models,
    BufferView<2> input_source_params,
    BufferView<4> gt_rgb_byte,
    BufferView<4> gt_alpha_byte,
    int mask_in_H, int mask_in_W,
    BufferView<4> gt_depth_byte,
    int depth_in_H, int depth_in_W,
    BufferView<4> gt_normal_byte,
    int normal_in_H, int normal_in_W,
    BufferView<3> face_axes,
    const std::vector<WarpFacePass>& face_passes,
    BufferView<1> bilagrid_cam_indices,
    const EngineStepConfig& cfg
) {
    if (cfg.optim.use_fused_proj_bwd_optim) {
        throw std::runtime_error(
            "split_batch is not compatible with use_fused_proj_bwd_optim "
            "(FPBO folds grad into the optim kernel).");
    }
    if (B_in <= 0)
        throw std::runtime_error("split_batch (warped): zero input images");
    if (K <= 0)
        throw std::runtime_error("split_batch (warped): K must be positive");

    // Faces are canonical pinhole. K == 1 is the re-distort path, whose
    // destination is the camera the parser fitted -- the input one.
    const std::string post_model = K > 1 ? "PINHOLE" : input_camera_model;
    const std::string post_dist  = K > 1 ? "NONE"    : input_distortion;

    const int C = face_passes.empty() ? 1 : (int)face_passes.size();
    const int64_t P = B_in * C;

    // One input image and one face size -> nothing to split; route through the
    // standard warped path so K cams are processed in one shot. grad_scale
    // stays at 1.0 (the normal post-batch normalization is correct).
    if (P == 1) {
        set_camera_params(out_W, out_H, post_model, post_dist,
                          post_viewmats, post_intrins, post_dist_coeffs);
        set_training_data_warped(input_camera_model, input_distortion,
                                 B_in, in_H, in_W, K, out_H, out_W,
                                 gt_rgb_byte, gt_alpha_byte,
                                 mask_in_H, mask_in_W,
                                 gt_depth_byte, depth_in_H, depth_in_W,
                                 gt_normal_byte, normal_in_H, normal_in_W,
                                 cfg.loss.input_depth_is_ray_depth,
                                 input_intrins, input_dist_coeffs,
                                 input_source_models, input_source_params,
                                 face_axes);
        return _engine_train_step_after_setup(
            step, max_steps, std::move(primitive), sh_degree, packed,
            bilagrid_cam_indices, cfg);
    }

    if (engine().background.enabled) {
        engine_set_background_step_params(cfg.background.seed,
                                          cfg.background.randomize_weight,
                                          cfg.loss.num_loss_scales,
                                          cfg.loss.loss_scale_min_pixels);
    }

    EngineStepConfig cfg_sub = cfg;
    const float beta_orig = cfg.loss.color_shift_reg_beta;
    if (beta_orig > 0.0f && beta_orig < 1.0f) {
        cfg_sub.loss.color_shift_reg_beta = powf(beta_orig, 1.0f / (float)P);
    }

    int64_t N_splats = engine().cur_num_splats;
    DeviceVector<float> accum_weight_sum;
    accum_weight_sum.resize(PoolSlot::EngSubbatchAccumWeightSum,
                            N_splats * accum_lanes(_step_accum_mode(cfg)));
    accum_weight_sum.zero();
    // Drop the previous step's re-pointed view (see per-sub-batch path).
    engine().fwd.accum_weight = DeviceVector<float>();
    engine().fwd.accum_mode = DensifyAccumMode::None;

    std::map<std::string, float> agg;
    BilagridRowsScope bilagrid_rows((int64_t)B_in * K);

    for (int64_t j = 0; j < B_in; ++j) {
        // Per-input-image slices (B_in axis).
        auto rgb_k   = _slice_rows(gt_rgb_byte,        j);
        auto mask_k  = _slice_rows(gt_alpha_byte,      j);
        auto dep_k   = _slice_rows(gt_depth_byte,      j);
        auto nrm_k   = _slice_rows(gt_normal_byte,     j);
        auto i_itr_k = _slice_rows(input_intrins,      j);
        auto i_dst_k = _slice_rows(input_dist_coeffs,  j);
        auto i_src_m_k = _slice_rows(input_source_models, j);
        auto i_src_p_k = _slice_rows(input_source_params, j);

        for (int c = 0; c < C; ++c) {
            // The faces of this pass, a run of the K axis at one size. Their
            // POST rows are contiguous because the run is.
            const int k0 = C == 1 ? 0 : face_passes[(size_t)c].k0;
            const int Kc = (C == 1 ? K : face_passes[(size_t)c].k1) - k0;
            const int Wc = C == 1 ? out_W : face_passes[(size_t)c].width;
            const int Hc = C == 1 ? out_H : face_passes[(size_t)c].height;
            const int64_t row = j * K + k0;
            engine().optim.skip_grad_zero = (j * C + c > 0);
            // A pass normalizes by its own camera count, so weighting it by
            // that count leaves every FACE weighted alike -- the same loss,
            // grad and densification score an unsplit batch would produce.
            EngineStepConfig cfg_pass = cfg_sub;
            const float w = (float)C * (float)Kc / (float)K;
            if (C > 1) {
                for (float& x : cfg_pass.loss.weights) x *= w;
                cfg_pass.loss.w_ssim *= w;
            }

            auto p_vmt_k = _slice_rows(post_viewmats,    row, Kc);
            auto p_itr_k = _slice_rows(post_intrins,     row, Kc);
            auto p_dst_k = _slice_rows(post_dist_coeffs, row, Kc);
            auto bgi_k   = _slice_rows(bilagrid_cam_indices, row, Kc);
            auto axes_k  = _slice_rows(face_axes, row, Kc);

            set_camera_params(Wc, Hc, post_model, post_dist,
                              p_vmt_k, p_itr_k, p_dst_k);
            set_training_data_warped(input_camera_model, input_distortion,
                                     /*B_in=*/1, in_H, in_W, Kc, Hc, Wc,
                                     rgb_k, mask_k,
                                     mask_in_H, mask_in_W,
                                     dep_k, depth_in_H, depth_in_W,
                                     nrm_k, normal_in_H, normal_in_W,
                                     cfg.loss.input_depth_is_ray_depth,
                                     i_itr_k, i_dst_k, i_src_m_k, i_src_p_k,
                                     axes_k);

            _set_cur_cam_indices(bgi_k);
            _engine_bilagrid_pass_rows(row, bgi_k);
            engine_viewer_capture_thumbnails(bgi_k);

            // Reported as they come: the pass weights average to 1, so the
            // mean below is the weighted total the loss actually is.
            auto ld = _engine_step_fwd_bwd_only(
                step, max_steps, primitive, sh_degree, packed, bgi_k, cfg_pass);

            if (engine().fwd.accum_weight.data_ptr() != nullptr) {
                _fold_accum_weight(accum_weight_sum, N_splats);
            }

            if (j == 0 && c == 0) {
                agg = std::move(ld);
            } else {
                for (auto& [key, val] : ld) {
                    auto it = agg.find(key);
                    if (it == agg.end()) agg.emplace(key, val);
                    else                 it->second += val;
                }
            }
        }
    }
    for (auto& [key, val] : agg) val /= (float)P;

    engine().fwd.accum_weight = accum_weight_sum;

    // grad_scale = 1/passes, NOT 1/B_post: each pass's loss kernel already
    // normalizes by 1/(cameras*H*W), so summing them over-counts by exactly
    // the pass count relative to the unsplit batch.
    engine().optim.skip_grad_zero      = false;
    engine().optim.grad_scale          = 1.0f / (float)P;
    engine().optim.zero_grad_in_optim  = true;

    _engine_step_optim_and_densify(step, max_steps, cfg, agg);

    engine().optim.grad_scale         = 1.0f;
    engine().optim.zero_grad_in_optim = false;

    return agg;
}


// Warp public entry: stage POST-split camera params at (out_W, out_H) and
// the byte GT through the fused warp kernel, then run the inner step.
std::map<std::string, float> engine_train_step_warped(
    int step, int max_steps,
    std::string primitive, int sh_degree, bool packed,
    // POST-split camera setup (B*K cameras, all PINHOLE).
    int out_W, int out_H,
    BufferView<3> post_viewmats,        // [B*K, 4, 4]
    BufferView<2> post_intrins,         // [B*K, 4]
    BufferView<2> post_dist_coeffs,     // [B*K, 8]
    // Warp inputs (operate on INPUT shape).
    std::string input_camera_model,       // "FISHEYE" / "EQUISOLID" / "EQUIRECTANGULAR"
    std::string input_distortion,
    int B_in, int in_H, int in_W,
    int K,
    BufferView<2> input_intrins,        // [B_in, 4]
    BufferView<2> input_dist_coeffs,    // [B_in, 8]
    BufferView<1> input_source_models,  // [B_in] int32 (nullable)
    BufferView<2> input_source_params,  // [B_in, 16]
    BufferView<4> gt_rgb_byte,          // [B_in, in_H, in_W, 3] u8/u16
    BufferView<4> gt_alpha_byte,        // [B_in, mask_in_H, mask_in_W, 1] u8 (nullable)
    int mask_in_H, int mask_in_W,
    BufferView<4> gt_depth_byte,        // [B_in, depth_in_H, depth_in_W, 1] u16/f32 (nullable)
    int depth_in_H, int depth_in_W,
    BufferView<4> gt_normal_byte,       // [B_in, normal_in_H, normal_in_W, 3] u8/f32 (nullable)
    int normal_in_H, int normal_in_W,
    BufferView<3> face_axes,            // [B_in*K, 3, 3]
    // Runs of equal-size faces; empty or one entry = one pass at out_W x out_H.
    const std::vector<WarpFacePass>& face_passes,
    // Bilagrid cam indices in the POST-split index space.
    BufferView<1> bilagrid_cam_indices,
    const EngineStepConfig& cfg
) {
    if (cfg.optim.split_batch || face_passes.size() > 1) {
        return _engine_train_step_split_warped(
            step, max_steps, std::move(primitive), sh_degree, packed,
            out_W, out_H, post_viewmats, post_intrins, post_dist_coeffs,
            std::move(input_camera_model), std::move(input_distortion), B_in, in_H, in_W, K,
            input_intrins, input_dist_coeffs,
            input_source_models, input_source_params,
            gt_rgb_byte, gt_alpha_byte, mask_in_H, mask_in_W,
            gt_depth_byte, depth_in_H, depth_in_W,
            gt_normal_byte, normal_in_H, normal_in_W,
            face_axes, face_passes, bilagrid_cam_indices, cfg);
    }
    // Faces are canonical pinhole; K == 1 (re-distort) keeps the camera the
    // parser fitted, which is the input one.
    set_camera_params(out_W, out_H,
                      K > 1 ? "PINHOLE" : input_camera_model,
                      K > 1 ? "NONE"    : input_distortion,
                      post_viewmats, post_intrins, post_dist_coeffs);
    // GT is warped on the fly into a float [B*K, out_H, out_W, 3] buffer.
    set_training_data_warped(input_camera_model, input_distortion,
                             B_in, in_H, in_W, K, out_H, out_W,
                             gt_rgb_byte, gt_alpha_byte,
                             mask_in_H, mask_in_W,
                             gt_depth_byte, depth_in_H, depth_in_W,
                             gt_normal_byte, normal_in_H, normal_in_W,
                             cfg.loss.input_depth_is_ray_depth,
                             input_intrins, input_dist_coeffs,
                             input_source_models, input_source_params,
                             face_axes);
    return _engine_train_step_after_setup(
        step, max_steps, std::move(primitive), sh_degree, packed,
        bilagrid_cam_indices, cfg);
}
