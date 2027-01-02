#pragma once

// SS_CONFIG_FIELDS drives the CLI, GUI, config.json and preset fields.
// Labels and help live in i18n/catalog/TrainFields.h; section and tier are
// display metadata and never reach disk. Rows must stay contiguous per section.
// Row: X(type, member, default, section, tier, choices).
// Vector types use aliases so their commas cannot split macro arguments.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <optional>
#include <set>
#include <string>

// Vector field types and their makers, so the table stays comma-free.
using TrainVec3i = std::array<int, 3>;
using TrainVec3f = std::array<float, 3>;
constexpr TrainVec3i train_v3i(int a, int b, int c) { return {a, b, c}; }
constexpr TrainVec3f train_v3f(float a, float b, float c) { return {a, b, c}; }

inline constexpr float kTrainInf = std::numeric_limits<float>::infinity();

// The headings, in the order they are listed. Their labels live in
// i18n/catalog/Train.h (section_*), which this header must not include.
inline constexpr const char* kTrainSections[] = {
    "run", "dataset", "scene", "splats", "detail", "loss",
    "geometry", "shape", "correction", "colorspace", "perf", "rates",
};
inline constexpr int kTrainNumSections =
    (int)(sizeof(kTrainSections) / sizeof(kTrainSections[0]));

inline int train_section_index(const char* section) {
    for (int i = 0; i < kTrainNumSections; i++)
        if (!std::strcmp(kTrainSections[i], section)) return i;
    return 0;
}

// Least specialist first, so "show me everything up to advanced" is a <=.
inline constexpr const char* kTrainTiers[] = {
    "basic", "advanced", "expert",
};
inline constexpr int kTrainNumTiers =
    (int)(sizeof(kTrainTiers) / sizeof(kTrainTiers[0]));

inline int train_tier_rank(const char* tier) {
    for (int i = 0; i < kTrainNumTiers; i++)
        if (!std::strcmp(kTrainTiers[i], tier)) return i;
    return kTrainNumTiers - 1;
}

// A path field's `choices` is "<folder>" or "<file>", a file optionally with
// the extension it takes ("<file>.ply"), behind "<data>/" when a relative path
// starts at the dataset folder. The GUI gives these a picker.
struct TrainPathSpec {
    bool is_path = false;
    bool folder = false;
    bool in_data = false;
    const char* extension = "";
};

inline TrainPathSpec train_path_spec(const char* choices) {
    TrainPathSpec s;
    if (!std::strncmp(choices, "<data>/", 7)) {
        s.in_data = true;
        choices += 7;
    }
    if (!std::strcmp(choices, "<folder>")) {
        s.is_path = s.folder = true;
    } else if (!std::strncmp(choices, "<file>", 6)) {
        s.is_path = true;
        s.extension = choices + 6;
    }
    return s;
}

// Any text at all, rather than one word from a list.
inline bool train_choices_free_form(const char* choices) {
    return !*choices || !std::strcmp(choices, "none") ||
           train_path_spec(choices).is_path;
}


inline bool train_choice_valid(const std::string& value, const char* choices) {
    if (train_choices_free_form(choices)) return true;
    const std::string options = choices;
    const std::string want = value.empty() ? "none" : value;
    size_t pos = 0;
    while (pos <= options.size()) {
        const size_t bar = options.find('|', pos);
        if (options.substr(pos, bar == std::string::npos ? std::string::npos : bar - pos) == want)
            return true;
        if (bar == std::string::npos) break;
        pos = bar + 1;
    }
    return false;
}


// ===========================================================================
// The field table
// ===========================================================================

#define SS_CONFIG_FIELDS(X) \
                                                                             \
    /* ==== run -- run control: where output goes, how long, checkpoints, viewer ==== */ \
    X(std::string, data, {}, "run", "basic", "<folder>")                     \
    X(std::string, resume, "", "run", "advanced", "<folder>")                \
    X(std::string, output_dir_prefix, "outputs", "run", "basic", "<folder>") \
    X(std::string, output_dir_name, "", "run", "basic", "none")              \
    X(int, num_iterations, 30000, "run", "basic", "")                        \
    X(int, steps_per_save, 2000, "run", "advanced", "")                      \
    X(bool, save_only_latest_checkpoint, true, "run", "advanced", "")        \
    X(bool, export_y_up, false, "run", "basic", "")                          \
    X(bool, export_refinement_score, false, "run", "advanced", "")           \
    X(bool, save_full_checkpoint, false, "run", "advanced", "")              \
    X(bool, save_eval_images, false, "run", "advanced", "")                  \
    X(bool, eval_lpips, true, "run", "advanced", "")                         \
    X(std::optional<bool>, eval_align, std::nullopt, "run", "advanced", "")  \
    X(bool, eval_on_faces, false, "run", "advanced", "")                     \
    X(std::string, lpips_checkpoints, "", "run", "advanced", "<folder>")     \
    X(bool, log_performance, false, "run", "advanced", "")                   \
    X(int, viewer_port, 7007, "run", "advanced", "")                         \
    X(bool, disable_viewer, false, "run", "advanced", "")                    \
    X(bool, keep_viewer_alive, true, "run", "advanced", "")                  \
    X(std::string, finish_command, "", "run", "basic", "none")               \
                                                                             \
    /* ==== dataset -- which files are read, and which images are held out ==== */ \
    X(std::string, data_format, "", "dataset", "basic", "colmap|nerfstudio|metashape|none") \
    X(std::string, image_dir, "images", "dataset", "basic", "<data>/<folder>") \
    X(std::string, mask_dir, "masks", "dataset", "basic", "<data>/<folder>") \
    X(std::string, mask_mode, "auto", "dataset", "basic", "auto|ignore|segment|segment_and_ignore|off") \
    X(bool, load_masks, true, "dataset", "basic", "")                        \
    X(std::optional<bool>, apply_loss_for_mask, std::nullopt, "dataset", "basic", "") \
    X(std::optional<bool>, preserve_background, std::nullopt, "dataset", "basic", "") \
    X(bool, flip_mask, false, "dataset", "basic", "")                        \
    X(float, mask_boundary_offset, 0.0f, "dataset", "advanced", "")          \
    X(std::string, depth_dir, "depths", "dataset", "basic", "<data>/<folder>") \
    X(std::string, normal_dir, "normals", "dataset", "basic", "<data>/<folder>") \
    X(bool, load_depths, true, "dataset", "basic", "")                       \
    X(bool, load_normals, true, "dataset", "basic", "")                      \
    X(float, depth_unit_scale_factor, 0.001f, "dataset", "expert", "")       \
    X(std::string, colmap_recon_dir, "", "dataset", "basic", "<data>/<folder>") \
    X(std::string, metashape_xml, "", "dataset", "advanced", "<data>/<file>.xml") \
    X(std::string, metashape_ply, "", "dataset", "advanced", "<data>/<file>.ply") \
    X(std::string, metashape_psx, "", "dataset", "advanced", "<data>/<file>.psx") \
    X(std::string, seed_pointcloud, "", "dataset", "basic", "<data>/<file>.ply") \
    X(std::string, init_ply, "", "dataset", "basic", "<file>.ply")           \
    X(bool, init_ply_add_points, false, "dataset", "advanced", "")           \
    X(std::string, partition, "", "dataset", "advanced", "<file>.json")      \
    X(int, partition_part, -1, "dataset", "advanced", "")                    \
    X(std::string, roi_region, "", "dataset", "advanced", "<data>/<file>.json") \
    X(float, roi_outside_weight, 1e-4f, "dataset", "advanced", "")           \
    X(float, roi_outside_opacity_decay, 1.0f, "dataset", "advanced", "")     \
    X(int, roi_splat_samples, 4, "dataset", "advanced", "")                  \
    X(bool, roi_mask_pixels, true, "dataset", "advanced", "")                \
    X(int, sampling_seed, 0, "dataset", "expert", "")                         \
    X(int, max_resolution, 0, "dataset", "basic", "")                         \
    X(float, train_resolution_divisor, 0.0f, "dataset", "basic", "")         \
    X(std::string, downscale_rounding_mode, "floor", "dataset", "advanced", "floor|ceil|round") \
    X(bool, cache_downscaled_images, true, "dataset", "advanced", "")        \
    X(std::optional<bool>, progressive_resolution, std::nullopt, "dataset", "basic", "") \
    X(int, progressive_resolution_start, 4, "dataset", "advanced", "")       \
    X(int, progressive_resolution_min_pixels, 1920, "dataset", "advanced", "") \
    X(float, progressive_resolution_full_at, 0.3f, "dataset", "advanced", "") \
    X(std::string, progressive_resolution_schedule, "", "dataset", "advanced", "none") \
    X(bool, progressive_splat_budget, true, "dataset", "advanced", "")       \
    X(std::string, progressive_splat_budget_schedule, "", "dataset", "advanced", "none") \
    X(std::string, eval_mode, "all", "dataset", "advanced", "fraction|filename|interval|all") \
    X(int, eval_interval, 8, "dataset", "advanced", "")                      \
    X(float, train_split_fraction, 0.9f, "dataset", "advanced", "")          \
    X(float, validation_fraction, 0.0f, "dataset", "expert", "")             \
    X(int, validation_every, 500, "dataset", "expert", "")                   \
    X(std::optional<bool>, validation_color_correct, std::nullopt, "dataset", "expert", "") \
    X(std::optional<bool>, validation_align, std::nullopt, "dataset", "expert", "") \
    X(int, early_stop_patience, 5, "dataset", "expert", "")                  \
    X(std::string, early_stop_metric, "psnr", "dataset", "expert", "psnr|ssim|both|either") \
    X(float, early_stop_min_delta, 0.01f, "dataset", "expert", "")           \
    X(float, early_stop_min_delta_ssim, 0.0003f, "dataset", "expert", "")    \
    X(bool, early_stop_restore_best, true, "dataset", "expert", "")          \
    X(bool, warp_to_pinhole, false, "dataset", "advanced", "")               \
    X(bool, warp_spherical_to_pinhole, true, "dataset", "advanced", "")      \
    X(std::string, warp_face_fit, "uniform", "dataset", "advanced", "uniform|per-face") \
    X(bool, warp_back_face, false, "dataset", "expert", "")                  \
                                                                             \
    /* ==== scene -- how the capture is placed, oriented and scaled ==== */  \
    X(std::string, exif_orientation, "orient", "scene", "advanced", "none|orient|apply") \
    X(std::string, orientation_method, "up", "scene", "expert", "pca|up|vertical|none|gsplat") \
    X(std::string, center_method, "poses", "scene", "expert", "poses|focus|none|gsplat") \
    X(bool, auto_scale_poses, true, "scene", "expert", "")                   \
    X(float, outlier_threshold, kTrainInf, "scene", "basic", "")             \
    X(std::string, scene_center, "auto", "scene", "basic", "auto|none|point-median|camera-median|camera-focus|point-mean|camera-mean") \
    X(float, scene_center_threshold, 20.0f, "scene", "expert", "")           \
    X(std::optional<float>, relative_scale, std::nullopt, "scene", "expert", "") \
                                                                             \
    /* ==== splats -- what a splat is and how the splats start out ==== */   \
    X(std::string, primitive, "3dgs", "splats", "basic", "3dgs|mip|3dgut|2dgs")   \
    X(int, sh_degree, 3, "splats", "basic", "")                              \
    X(int, sb_lobes, 0, "splats", "basic", "")                               \
    X(int, sh_degree_warmup_every, 0, "splats", "expert", "")             \
    X(std::string, background_mode, "black", "splats", "basic", "black|color|skybox") \
    X(TrainVec3f, background_color, train_v3f(0.0f, 0.0f, 0.0f), "splats", "basic", "") \
    X(std::string, background_transparency_suppression, "none", "splats", "basic", "none|noise|pseudorandom|random") \
    X(int, background_sh_degree, 4, "splats", "advanced", "")                \
    X(std::string, background_skybox_format, "sv_1", "splats", "advanced", "sh|sv|sv_1") \
    X(int, background_sv_cells, 256, "splats", "advanced", "")               \
    X(std::optional<bool>, background_from_photos, std::nullopt, "splats", "advanced", "") \
    X(bool, background_find_sky, true, "splats", "advanced", "")             \
    X(int, background_export_height, 512, "splats", "basic", "")          \
    X(bool, background_export_y_up, true, "splats", "basic", "")          \
    X(int, background_noise_warmup, 2000, "splats", "expert", "")            \
    X(float, background_noise_pre_warmup, 0.25f, "splats", "expert", "")     \
    X(bool, background_match_luminance, false, "splats", "advanced", "")     \
    X(float, viewer_kernel_fraction, 0.3f, "splats", "advanced", "")         \
    X(std::optional<float>, scale_init, 0.35f, "splats", "advanced", "") \
    X(std::optional<float>, opacity_init, std::nullopt, "splats", "advanced", "") \
    X(bool, suppress_initial_scales, false, "splats", "expert", "")          \
    X(std::string, random_init, "auto", "splats", "advanced", "never|auto|always") \
    X(float, random_init_fraction, 0.1f, "splats", "advanced", "")          \
    X(std::string, random_init_distribution, "isotropic-gaussian", "splats", "expert", "isotropic-gaussian|anisotropic-gaussian|ellipsoid|box") \
    X(std::string, random_init_center, "camera-median", "splats", "expert", "camera-median|camera-focus|camera-mean|origin") \
    X(std::string, random_init_spread, "median", "splats", "expert", "median|mean") \
    X(float, random_init_std, 1.0f, "splats", "expert", "")                  \
    X(bool, stereo_init, false, "splats", "advanced", "")                   \
    X(int, stereo_init_max_points, 256000, "splats", "advanced", "")        \
    X(int, stereo_init_anchors, 28, "splats", "expert", "")                 \
                                                                             \
    /* ==== detail -- how many splats there are and where they go ==== */    \
    X(std::string, quality, "medium", "detail", "basic", "low|medium|high|ultra") \
    X(std::string, speed, "quality", "detail", "basic", "quality|balanced|fast|ultrafast") \
    X(int, cap_max, 1000000, "detail", "basic", "")                          \
    X(std::string, distraction_robustness, "off", "detail", "basic", "off|mild|strong") \
    X(float, min_init_fraction, 0.1f, "detail", "basic", "")                 \
    X(float, growth_factor, 1.05f, "detail", "advanced", "")                 \
    X(float, min_opacity, 0.005f, "detail", "advanced", "")                  \
    X(std::string, dead_criterion, "either", "detail", "advanced", "opacity|max_weight|either") \
    X(float, min_weight, 0.05f, "detail", "advanced", "")                    \
    X(float, max_dead_fraction, 0.02f, "detail", "expert", "")               \
    X(int, refine_every, 100, "detail", "advanced", "")                      \
    X(int, refine_start_iter, 500, "detail", "expert", "")                   \
    X(int, refine_stop_num_iter, 2500, "detail", "advanced", "")             \
    X(int, refine_stop_iter, 14000, "detail", "advanced", "")                \
    X(float, noise_lr, 160.0f, "detail", "expert", "")                        \
    X(float, noise_lr_final, 1.6f, "detail", "expert", "")                   \
    X(bool, noise_gate_peak_weight, false, "detail", "expert", "")           \
    X(std::string, densify_score_mode, "mean", "detail", "basic", "mean|max|median|geom") \
    X(float, densify_score_blend_world_grad, 0.0f, "detail", "advanced", "") \
    X(std::string, densify_loss_map_mode, "auto", "detail", "basic", "auto|none|loss_full|ssim_full|ssim_cs|ssim_structure|s_cielab|flip|flip_feature|edge_aware|robust_edge_aware|loss_full_nms|ssim_full_nms|ssim_cs_nms|ssim_structure_nms|s_cielab_nms|flip_nms|flip_feature_nms") \
    X(float, densify_robust_edge_aware_quantile, 0.9f, "detail", "basic", "")\
    X(float, densify_nms_falloff, 0.5f, "detail", "advanced", "")            \
    X(bool, densify_loss_map_normalize, false, "detail", "advanced", "")     \
    X(float, densify_loss_map_clip_quantile, 1.0f, "detail", "advanced", "") \
    X(float, densify_loss_map_power, 2.0f, "detail", "advanced", "")         \
    X(std::string, densify_accum_mode, "sum", "detail", "basic", "max|sum|avg") \
    X(float, densify_score_power, 0.2f, "detail", "advanced", "")            \
    X(float, densify_score_clip_quantile, 1.0f, "detail", "advanced", "")    \
    X(float, densify_final_score_power, 1.0f, "detail", "advanced", "")      \
    X(bool, densify_learned_score, false, "detail", "advanced", "")          \
    X(float, densify_oversize_split_fraction, 0.15f, "detail", "advanced", "") \
    X(float, densify_oversize_score_blend, 1.0f, "detail", "advanced", "")   \
    X(bool, use_long_axis_split, true, "detail", "expert", "")               \
    X(TrainVec3f, long_axis_split_opacity_k, train_v3f(0.5f, 0.55f, 15000.0f), "detail", "basic", "") \
    X(float, max_split_fraction, 0.1f, "detail", "advanced", "")             \
    X(float, densify_min_split_opacity, 0.05f, "detail", "advanced", "")     \
    X(bool, split_weight_by_renders, false, "detail", "advanced", "")        \
    X(bool, reset_split_parent, false, "detail", "advanced", "")             \
    X(float, min_relocate_fraction, 0.02f, "detail", "advanced", "")    \
    X(float, dead_after_epochs, 2.0f, "detail", "advanced", "")              \
    X(float, max_screen_size, 0.3f, "detail", "basic", "")                   \
    X(float, max_screen_size_clip_hardness, 1.5f, "detail", "basic", "")     \
    X(float, max_screen_size_penalty, 1.0f, "detail", "basic", "")           \
    X(float, max_world_size, kTrainInf, "detail", "expert", "")              \
                                                                             \
    /* ==== loss -- how the render is compared against the photo ==== */     \
    X(float, ssim_lambda, 0.2f, "loss", "basic", "")                         \
    X(std::string, perceptual_loss, "ssim_blur_tolerant", "loss", "advanced", "ssim|ssim_blur_tolerant|s_cielab|flip") \
    X(float, l1_weight, 1.0f, "loss", "basic", "")                           \
    X(float, l2_weight, 0.0f, "loss", "basic", "")                           \
    X(float, l1_weight_y, 0.0f, "loss", "advanced", "")                      \
    X(float, l2_weight_y, 0.0f, "loss", "advanced", "")                      \
    X(float, l2_weight_u, 0.0f, "loss", "advanced", "")                      \
    X(float, l2_weight_v, 0.0f, "loss", "advanced", "")                      \
    X(int, loss_scale_min_pixels, 1920, "loss", "advanced", "")              \
    X(int, num_loss_scales, 0, "loss", "advanced", "")                       \
    X(float, alpha_loss_weight, 0.5f, "loss", "basic", "")                   \
    X(int, alpha_loss_warmup, 2500, "loss", "advanced", "")                  \
    X(std::string, alpha_loss_warmup_schedule, "quadratic", "loss", "advanced", "linear|cosine|quadratic|quartic|step") \
    X(float, alpha_loss_weight_under, 0.0f, "loss", "basic", "")             \
    X(float, loss_saturation_threshold, -1.0f, "loss", "advanced", "")       \
    X(float, loss_luminance_normalization, 0.0f, "loss", "advanced", "")     \
    X(std::string, view_sampling, "uniform", "loss", "basic", "uniform|deficit") \
    X(float, view_deficit_power, 0.5f, "loss", "advanced", "")               \
    X(float, view_deficit_max_ratio, 8.0f, "loss", "advanced", "")           \
                                                                             \
    /* ==== geometry -- how crisp the surfaces come out, and depth/normal guidance ==== */ \
    X(std::string, floater_suppression, "off", "geometry", "basic", "off|mild|moderate|strong") \
    X(float, depth_distortion_reg, 0.0f, "geometry", "basic", "")            \
    X(float, normal_distortion_reg, 0.0f, "geometry", "basic", "")           \
    X(float, rgb_distortion_reg, 0.0f, "geometry", "basic", "")              \
    X(int, distortion_reg_warmup, 8000, "geometry", "basic", "")             \
    X(std::string, distortion_reg_warmup_schedule, "quartic", "geometry", "advanced", "linear|cosine|quadratic|quartic|step") \
    X(float, pgsr_smooth_weight, 0.0f, "geometry", "advanced", "")          \
    X(float, pgsr_geo_weight, 0.0f, "geometry", "advanced", "")             \
    X(float, pgsr_ncc_weight, 0.0f, "geometry", "advanced", "")             \
    X(int, pgsr_neighbors, 4, "geometry", "advanced", "")                   \
    X(float, pgsr_reprojection_threshold, 1.0f, "geometry", "advanced", "") \
    X(int, pgsr_warmup, 3000, "geometry", "advanced", "")                   \
    X(std::string, pgsr_warmup_schedule, "linear", "geometry", "advanced", "linear|cosine|quadratic|quartic|step") \
    X(float, normal_reg_weight, 0.0f, "geometry", "basic", "")               \
    X(float, alpha_reg_weight, 0.0f, "geometry", "basic", "")                \
    X(int, alpha_reg_warmup, 12000, "geometry", "advanced", "")              \
    X(std::string, alpha_reg_warmup_schedule, "linear", "geometry", "advanced", "linear|cosine|quadratic|quartic|step") \
    X(float, depth_supervision_weight, 0.0f, "geometry", "basic", "")        \
    X(float, normal_supervision_weight, 0.01f, "geometry", "basic", "")      \
    X(std::optional<bool>, input_depth_is_ray_depth, std::nullopt, "geometry", "basic", "") \
    X(float, mean_median_depth_weight, 0.0f, "geometry", "advanced", "")     \
    X(float, median_depth_normal_reg_weight, 0.0f, "geometry", "expert", "") \
    X(float, median_normal_supervision_weight, 0.0f, "geometry", "expert", "") \
    X(float, median_render_normal_reg_weight, 0.0f, "geometry", "expert", "")\
    X(int, median_warmup, 8000, "geometry", "expert", "")                    \
    X(std::string, median_warmup_schedule, "quartic", "geometry", "expert", "linear|cosine|quadratic|quartic|step") \
    X(int, pca_reg_neighbors, 0, "geometry", "advanced", "")                 \
    X(std::string, pca_reg_knn, "morton-best", "geometry", "advanced", "exact|exact-cached|morton|morton-cached|morton-best|morton-best-cached") \
    X(int, pca_reg_window, 0, "geometry", "expert", "")                      \
    X(int, pca_reg_refresh_every, 0, "geometry", "expert", "")               \
    X(int, pca_reg_start_iter, 7000, "geometry", "advanced", "")             \
    X(float, pca_reg_weight, 0.1f, "geometry", "advanced", "")               \
    X(std::optional<float>, pca_reg_weight_final, 1.0f, "geometry", "advanced", "") \
    X(std::string, pca_reg_schedule, "linear", "geometry", "expert", "linear|exponential|cosine") \
    X(float, pca_reg_tangent_weight, 0.001f, "geometry", "advanced", "")     \
    X(float, pca_reg_normal_weight, 0.1f, "geometry", "advanced", "")        \
    X(float, pca_reg_surfel_weight, 0.0f, "geometry", "expert", "")        \
    X(float, pca_reg_erank_weight, 0.01f, "geometry", "advanced", "")        \
    X(float, pca_reg_transparency_weight, 0.0f, "geometry", "expert", "")  \
    X(std::string, pca_reg_covariance, "centers", "geometry", "expert", "centers|opacity-centers|gaussian-mixture") \
    X(bool, pca_reg_scale_agnostic, true, "geometry", "expert", "")       \
                                                                             \
    /* ==== shape -- keeping individual splats compact and well behaved ==== */ \
    X(float, opacity_reg, 0.01f, "shape", "basic", "")                      \
    X(bool, reg_rendered_only, true, "shape", "advanced", "")                \
    X(float, scale_reg, 0.01f, "shape", "basic", "")                         \
    X(float, opacity_reg_decay_power, 1.0f, "shape", "expert", "")           \
    X(float, scale_reg_decay_power, 0.4f, "shape", "expert", "")             \
    X(float, opacity_decay, 0.0f, "shape", "basic", "")                      \
    X(float, scale_decay, 0.0f, "shape", "basic", "")                        \
    X(float, erank_reg, 0.001f, "shape", "basic", "")                        \
    X(int, erank_reg_warmup, 0, "shape", "advanced", "")                     \
    X(std::string, erank_reg_warmup_schedule, "linear", "shape", "advanced", "linear|cosine|quadratic|quartic|step") \
    X(float, erank_reg_s3, 0.0f, "shape", "advanced", "")                    \
    X(int, erank_reg_s3_warmup, 8000, "shape", "advanced", "")               \
    X(std::string, erank_reg_s3_warmup_schedule, "quadratic", "shape", "advanced", "linear|cosine|quadratic|quartic|step") \
    X(float, scale_regularization_weight, 0.0f, "shape", "advanced", "")     \
    X(float, max_gauss_ratio, 10.0f, "shape", "advanced", "")                \
    X(float, dc_reg, 0.001f, "shape", "basic", "")                           \
    X(float, sh_reg, 0.025f, "shape", "basic", "")                            \
    X(float, sb_reg, 0.025f, "shape", "basic", "")                           \
    X(float, overexposure_reg, 0.0f, "shape", "advanced", "")                \
    X(float, quat_norm_reg, 0.01f, "shape", "advanced", "")                  \
                                                                             \
    /* ==== correction -- per-photo exposure, white balance and lens response ==== */ \
    X(bool, use_bilateral_grid, true, "correction", "basic", "")             \
    X(std::string, bilagrid_type, "ppisp", "correction", "basic", "affine|ppisp|loglinear") \
    X(TrainVec3i, bilagrid_shape, train_v3i(16, 16, 8), "correction", "basic", "") \
    X(float, bilagrid_tv_loss_weight, 10.0f, "correction", "advanced", "")   \
    X(float, color_shift_reg_weight, 0.0f, "correction", "advanced", "")     \
    X(int, color_shift_reg_ema_period, 750, "correction", "expert", "")      \
    X(bool, use_bilateral_grid_for_geometry, true, "correction", "advanced", "") \
    X(TrainVec3i, bilagrid_shape_geometry, train_v3i(8, 8, 4), "correction", "advanced", "") \
    X(float, bilagrid_tv_loss_weight_geometry, 10.0f, "correction", "advanced", "") \
    X(bool, use_adagrad_bilagrid_optim, true, "correction", "advanced", "")  \
    X(bool, use_ppisp, true, "correction", "basic", "")                      \
    X(std::string, ppisp_param_type, "no_crf_no_vig", "correction", "basic", "original|rqs|no_crf|no_crf_clamp|no_crf_no_vig|no_crf_no_vig_clamp") \
    X(bool, ppisp_exposure_from_exif, false, "correction", "basic", "")      \
    X(bool, ppisp_exposure_arithmetic_mean, true, "correction", "expert", "") \
    X(bool, apply_ppisp_before_bilagrid, true, "correction", "advanced", "") \
    X(bool, apply_ppisp_before_color_space, false, "correction", "advanced", "") \
    X(bool, use_adagrad_ppisp_optim, true, "correction", "advanced", "")     \
    X(float, ppisp_reg_exposure_mean, 1.0f, "correction", "advanced", "")    \
    X(float, ppisp_reg_color_mean, 1.0f, "correction", "advanced", "")       \
    X(float, ppisp_reg_vig_center, 0.02f, "correction", "advanced", "")      \
    X(float, ppisp_reg_vig_non_pos, 0.01f, "correction", "advanced", "")     \
    X(float, ppisp_reg_vig_channel_var, 0.1f, "correction", "advanced", "")  \
    X(float, ppisp_reg_crf_channel_var, 0.1f, "correction", "advanced", "")  \
    X(float, bilagrid_adagrad_lr, 0.04f, "correction", "advanced", "")       \
    X(float, bilagrid_adagrad_depth_lr, 0.04f, "correction", "expert", "")   \
    X(float, bilagrid_adagrad_normal_lr, 0.01f, "correction", "advanced", "")\
    X(float, ppisp_adagrad_lr, 0.1f, "correction", "advanced", "")           \
    X(float, bilagrid_lr, 0.002f, "correction", "advanced", "")              \
    X(std::optional<float>, bilagrid_lr_final, 0.0001f, "correction", "advanced", "") \
    X(int, bilagrid_lr_warmup, 1000, "correction", "expert", "")             \
    X(float, bilagrid_depth_lr, 0.002f, "correction", "expert", "")          \
    X(std::optional<float>, bilagrid_depth_lr_final, 0.0001f, "correction", "expert", "") \
    X(int, bilagrid_depth_lr_warmup, 2000, "correction", "expert", "")       \
    X(float, bilagrid_normal_lr, 0.0005f, "correction", "advanced", "")      \
    X(std::optional<float>, bilagrid_normal_lr_final, 4e-05f, "correction", "advanced", "") \
    X(int, bilagrid_normal_lr_warmup, 2000, "correction", "advanced", "")    \
    X(float, ppisp_lr, 0.002f, "correction", "advanced", "")                 \
    X(std::optional<float>, ppisp_lr_final, 2e-05f, "correction", "advanced", "") \
    X(int, ppisp_lr_warmup, 500, "correction", "advanced", "")               \
    X(std::string, calib_correction, "basic", "correction", "basic", "off|basic|accurate") \
    X(bool, use_calib_warp, true, "correction", "basic", "")                 \
    X(int, calib_warp_grid, 9, "correction", "advanced", "")                 \
    X(bool, calib_warp_parallax, false, "correction", "basic", "")           \
    X(int, calib_warp_start_iter, 1000, "correction", "expert", "")          \
    X(float, calib_warp_step, 0.5f, "correction", "expert", "")              \
    X(float, calib_warp_smooth, 0.05f, "correction", "expert", "")           \
                                                                             \
    /* ==== colorspace -- linear vs display encoding, and which gamut ==== */\
    X(std::optional<bool>, image_color_is_linear, std::nullopt, "colorspace", "basic", "") \
    X(std::string, image_color_transfer, "", "colorspace", "advanced", "srgb|srgb-clamped|aces|filmic|uncharted2|none") \
    X(std::string, image_color_gamut, "", "colorspace", "basic", "Rec.709|ACES2065-1|ACEScg|Rec.2020|AdobeRGB|ProPhotoRGB|DCI-P3|none") \
    X(std::optional<bool>, splat_color_is_linear, std::nullopt, "colorspace", "basic", "") \
    X(std::string, splat_color_transfer, "", "colorspace", "advanced", "srgb|srgb-clamped|aces|filmic|uncharted2|none") \
    X(std::string, splat_color_gamut, "", "colorspace", "basic", "Rec.709|ACES2065-1|ACEScg|Rec.2020|AdobeRGB|ProPhotoRGB|DCI-P3|none") \
    X(std::optional<bool>, point_color_is_linear, std::nullopt, "colorspace", "basic", "") \
    X(std::string, point_color_transfer, "", "colorspace", "advanced", "srgb|srgb-clamped|aces|filmic|uncharted2|none") \
    X(std::string, point_color_gamut, "", "colorspace", "basic", "Rec.709|ACES2065-1|ACEScg|Rec.2020|AdobeRGB|ProPhotoRGB|DCI-P3|none") \
                                                                             \
    /* ==== perf -- speed and memory; none of these change the result ==== */\
    X(std::string, cache_images, "disk", "perf", "basic", "cpu|disk")        \
    X(int, train_batch_size, 0, "perf", "basic", "")                         \
    X(float, batch_reference, 800.0f, "perf", "advanced", "")                \
    X(float, batch_exponent, 1.0f, "perf", "advanced", "")                   \
    X(float, min_renders_per_refine, 0.0f, "perf", "basic", "")              \
    X(float, render_quantile, 0.1f, "perf", "advanced", "")                  \
    X(int, max_train_batch_size, -1, "perf", "advanced", "")                 \
    X(bool, split_batch, true, "perf", "advanced", "")                       \
    X(bool, use_fused_proj_bwd_optim, true, "perf", "advanced", "")          \
    X(bool, packed, true, "perf", "advanced", "")                            \
    X(int, quantization_level, 1, "perf", "advanced", "")                    \
    X(int, bin_tile_size, 0, "perf", "expert", "")                           \
    X(bool, preallocate_splat_tensors, true, "perf", "expert", "")           \
                                                                             \
    /* ==== rates -- how fast each splat parameter is allowed to change ==== */ \
    X(float, projective_depth_lr, 0.01f, "rates", "advanced", "")          \
    X(std::optional<float>, projective_depth_lr_final, 0.0001f, "rates", "advanced", "") \
    X(float, means_lr, 0.000256f, "rates", "basic", "")                      \
    X(std::optional<float>, means_lr_final, 3.2e-06f, "rates", "basic", "")  \
    X(float, scales_lr, 0.02f, "rates", "basic", "")                         \
    X(std::optional<float>, scales_lr_final, 0.005f, "rates", "basic", "")   \
    X(float, quats_lr, 0.0015f, "rates", "basic", "")                        \
    X(float, opacities_lr, 0.025f, "rates", "basic", "")                     \
    X(float, features_dc_lr, 0.005f, "rates", "basic", "")                   \
    X(float, features_sh_lr, 0.00025f, "rates", "basic", "")                 \
    X(bool, sh_relative_step, true, "rates", "advanced", "")                 \
    X(float, features_sb_lr, 0.0025f, "rates", "basic", "")                  \
    X(float, late_lr_scale, 0.1f, "rates", "advanced", "")                   \
    X(float, late_lr_start, 0.85f, "rates", "advanced", "")                  \
    X(float, rate_boost, 1.0f, "rates", "advanced", "")                      \
    X(int, rate_boost_steps, 0, "rates", "advanced", "")                     \
    X(float, schedule_scale, 1.0f, "rates", "advanced", "")                  \
    X(float, background_dc_lr, 0.0025f, "rates", "advanced", "")             \
    X(float, background_sh_lr, 0.0005f, "rates", "advanced", "")             \
    X(float, background_sv_color_lr, 0.001f, "rates", "expert", "")          \
    X(float, background_sv_site_lr, 0.002f, "rates", "expert", "")           \
    X(float, background_sv_sharpness_lr, 0.006f, "rates", "expert", "")      \
    X(std::optional<int>, max_steps, std::nullopt, "rates", "advanced", "")  \
    X(bool, use_scale_agnostic_mean, true, "rates", "expert", "")            \
    X(bool, use_per_splat_bias_correction, true, "rates", "expert", "")      \
    /* end */


// ===========================================================================
// The config struct, expanded from the table above
// ===========================================================================

struct TrainConfig {
#define SS_DECLARE_FIELD(type, member, default_, section, tier, choices)      \
    type member = default_;
    SS_CONFIG_FIELDS(SS_DECLARE_FIELD)
#undef SS_DECLARE_FIELD

    bool pgsr_enabled() const {
        return pgsr_smooth_weight > 0 || pgsr_geo_weight > 0 || pgsr_ncc_weight > 0;
    }
};

// Fields whose default ({}) is not a usable value. Checked after flag
// parsing, so --help still works without them.
#define SS_CONFIG_REQUIRED_FIELDS(X) \
    X(data) \
    /* end */

// Section headings can move without changing which fields invalidate the
// GUI's parsed dataset; warping and depth flags span several headings.
#define SS_DATASET_PARSE_FIELDS(X) \
    X(data) X(data_format) X(colmap_recon_dir) X(seed_pointcloud) X(image_dir) X(mask_dir) \
    X(depth_dir) X(normal_dir) X(metashape_xml) X(metashape_ply) \
    X(metashape_psx) X(train_resolution_divisor) X(max_resolution) X(downscale_rounding_mode) \
    X(exif_orientation) X(orientation_method) X(center_method) X(auto_scale_poses) \
    X(outlier_threshold) X(scene_center) X(scene_center_threshold) X(eval_mode) \
    X(train_split_fraction) \
    X(eval_interval) X(depth_unit_scale_factor) X(validation_fraction) \
    X(warp_to_pinhole) X(warp_spherical_to_pinhole) X(warp_face_fit) \
    X(warp_back_face) \
    X(load_masks) \
    X(load_depths) X(load_normals) X(relative_scale) \
    X(cap_max) X(random_init) X(random_init_fraction) X(random_init_distribution) \
    X(random_init_center) X(random_init_spread) X(random_init_std) \
    X(stereo_init) X(stereo_init_max_points) X(stereo_init_anchors) \
    X(roi_region) \
    /* end */


// ===========================================================================
// Schedule scale -- step counts are stated for a full-length run
// ===========================================================================

// The step counts schedule_scale plays faster or slower. Validation, saving
// and the hand-written "step:value" schedules keep the steps they name.
#define SS_SCHEDULE_STEP_FIELDS(X) \
    X(refine_every) X(refine_start_iter) X(refine_stop_num_iter) X(refine_stop_iter) \
    X(distortion_reg_warmup) X(pgsr_warmup) X(alpha_reg_warmup) X(median_warmup) \
    X(alpha_loss_warmup) \
    X(pca_reg_start_iter) X(erank_reg_warmup) X(erank_reg_s3_warmup) \
    X(bilagrid_lr_warmup) X(bilagrid_depth_lr_warmup) X(bilagrid_normal_lr_warmup) \
    X(ppisp_lr_warmup) X(calib_warp_start_iter) X(background_noise_warmup) \
    X(sh_degree_warmup_every) \
    /* end */

// Refining more often than this costs time without placing splats better.
inline constexpr int kMinRefineEvery = 10;

// Applies schedule_scale to the step counts of `c`, once, for the run that
// uses it. Where the refine interval hits its floor, each round grows by the
// rounds it stands for, so cap_max is reached at the same share of the run.
inline void train_scale_schedule(TrainConfig& c) {
    const float s = c.schedule_scale;
    if (!(s > 0.0f) || s == 1.0f) return;
    const float every = (float)c.refine_every * s;
#define SS_SCALE_STEPS(f) \
    if (c.f > 0) c.f = std::max(1, (int)std::lround((float)c.f * s));
    SS_SCHEDULE_STEP_FIELDS(SS_SCALE_STEPS)
#undef SS_SCALE_STEPS
    c.long_axis_split_opacity_k[2] *= s;
    if (c.refine_every > 0 && c.refine_every < kMinRefineEvery) {
        const float rounds = (float)kMinRefineEvery / every;
        c.refine_every = kMinRefineEvery;
        c.growth_factor = std::pow(c.growth_factor, rounds);
        c.max_split_fraction = std::min(c.max_split_fraction * rounds, 1.0f);
    }
}

// Puts back the fields train_scale_schedule() changed, as `from` has them:
// config.json keeps what was set, and a resumed run scales it again.
inline void train_unscale_schedule(TrainConfig& c, const TrainConfig& from) {
#define SS_COPY_STEPS(f) c.f = from.f;
    SS_SCHEDULE_STEP_FIELDS(SS_COPY_STEPS)
#undef SS_COPY_STEPS
    c.long_axis_split_opacity_k = from.long_axis_split_opacity_k;
    c.growth_factor = from.growth_factor;
    c.max_split_fraction = from.max_split_fraction;
}

// What a --speed level sets. The short levels differ in length alone, so a
// step count raised by hand gives what the next level would. A schedule that
// follows the run length instead scored no better and worse on sparse seeds.
struct TrainSpeed {
    float run_share, schedule_scale, rate_boost, boost_share;
    bool reset_split_parent;
};
inline TrainSpeed train_speed(const std::string& speed) {
    // The boost holds for the longest of them, then fades: see rate_boost_steps.
    constexpr float quick = 1.0f / 30.0f, boost = 2.0f, held = 0.25f;
    if (speed == "balanced") return {0.25f, quick, boost, held, true};
    if (speed == "fast") return {0.125f, quick, boost, held, true};
    if (speed == "ultrafast") return {1.0f / 30.0f, quick, boost, held, true};
    return {1.0f, 1.0f, 1.0f, 0.0f, false};
}
// The fields a level sets, beside the step count.
inline constexpr const char* kTrainSpeedFields[] = {
    "schedule_scale", "rate_boost", "rate_boost_steps", "reset_split_parent",
    "long_axis_split_opacity_k"};
// A short level's split halves start less faint for its first 1500 steps. Counted
// in steps before the schedule scale, so a level trained longer ends as the next.
inline TrainVec3f train_quick_split_opacity() { return train_v3f(0.7f, 0.55f, 45000.0f); }


// ===========================================================================
// Presets -- named bundles of default overrides, selected as
// `spirula train <preset>`. "3dgs" is the base config and applies nothing.
// ===========================================================================

// Just the names the command line and checkpoints spell; labels and help are in
// i18n/catalog/Train.h, kept out of this widely included header. app/cli/main.cpp
// and app/gui/PresetPickers.cpp static_assert that the two lists match in length.
struct TrainPresetInfo { const char* name; };
inline constexpr TrainPresetInfo kTrainPresets[] = {
    {"3dgs"},
    {"360-camera"},
    {"in-the-wild"},
    {"centered-object"},
    {"hdr"},
    {"synthetic"},
    {"meshing"},
};

inline bool train_apply_preset(TrainConfig& c, const std::string& name) {
    if (name == "3dgs") {
        return true;
    }
    if (name == "360-camera") {
        c.warp_to_pinhole = true;
        c.mask_boundary_offset = -0.005f;
        // c.primitive = "mip";
        c.erank_reg = 0.01f;
        c.long_axis_split_opacity_k = {0.5f, 0.55f, 15000.0f};
        return true;
    }
    if (name == "in-the-wild") {
        c.outlier_threshold = 10.0f;
        c.load_depths = true;
        c.load_normals = true;
        c.mask_boundary_offset = -0.005f;
        c.floater_suppression = "strong";
        // c.distraction_robustness = "strong";
        c.sh_degree_warmup_every = 0;
        c.long_axis_split_opacity_k = {0.5f, 0.55f, 30000.0f};
        c.noise_lr = 20.0f;
        c.noise_lr_final = 0.2f;
        c.erank_reg = 0.1f;
        c.means_lr = 1e-4f;
        c.means_lr_final = 2e-07f;
        return true;
    }
    if (name == "centered-object") {
        c.cap_max = 200000;
        c.apply_loss_for_mask = true;
        c.background_mode = "skybox";
        c.alpha_loss_warmup = 1000;
        c.alpha_loss_warmup_schedule = "cosine";
        c.depth_distortion_reg = 0.01f;
        // c.rgb_distortion_reg = 0.01f;
        c.erank_reg = 0.05f;
        c.projective_depth_lr = 0.0f;
        c.projective_depth_lr_final = 0.0f;
        return true;
    }
    if (name == "hdr") {
        c.splat_color_gamut = "ACEScg";
        c.splat_color_is_linear = true;
        c.image_color_gamut = "Rec.709";
        c.image_color_is_linear = false;
        // c.image_color_transfer = "srgb-clamped";
        // c.apply_ppisp_before_color_space = true;
        // c.ppisp_adagrad_lr = 0.25f;
        c.ppisp_exposure_from_exif = true;
        c.background_transparency_suppression = "random";
        c.background_match_luminance = true;
        // c.depth_distortion_reg = 0.01f;
        c.loss_saturation_threshold = 0.98f;
        // c.loss_luminance_normalization = 0.5f;
        c.dc_reg = 0.0f;
        c.max_screen_size = 0.15f;
        // c.features_dc_lr = 0.0015f;
        c.features_sh_lr = 0.001f;  // for sh_relative_step; off takes 1e-4
        c.ssim_lambda = 0.1f;
        c.min_weight = 0.005f;
        return true;
    }
    if (name == "synthetic") {
        // c.min_init_fraction = 0.02f;
        c.use_bilateral_grid = false;
        c.use_ppisp = false;
        c.calib_correction = "off";
        c.use_bilateral_grid_for_geometry = false;
        c.long_axis_split_opacity_k = {0.5f, 0.55f, 25000.0f};
        return true;
    }
    if (name == "meshing") {
        // c.primitive = "mip";
        c.primitive = "3dgut";
        c.sh_degree = 1;
        c.sb_lobes = 2;
        // c.dc_reg = 10.0f;
        // c.sh_reg = 10.0f;
        // c.overexposure_reg = 10.0f;
        c.background_transparency_suppression = "noise";
        // c.depth_distortion_reg = 0.01f;
        c.floater_suppression = "strong";
        c.normal_distortion_reg = 0.01f;
        c.normal_reg_weight = 0.04f;
        c.mean_median_depth_weight = 0.01f;
        c.median_depth_normal_reg_weight = 0.01f;
        // c.normal_supervision_weight = 0.01f;
        c.median_normal_supervision_weight = 0.01f;
        c.median_render_normal_reg_weight = 0.01f;
        c.erank_reg = 0.01f;
        c.erank_reg_s3 = 0.01f;
        c.pgsr_smooth_weight = 0.0f;
        c.pgsr_geo_weight = 0.02f;
        c.pgsr_ncc_weight = 0.1f;
        return true;
    }
    (void)c;
    return false;
}


// ===========================================================================
// Macro options -- one basic flag that moves a handful of specialist ones
// ===========================================================================

// Resolution order is: base defaults -> preset -> macros -> whatever the user
// set. A macro never overwrites a field the user set by hand; that is what
// `explicit_flags` is for (the CLI's `seen` set, the GUI's edited-field set),
// and it is why the flags a macro moves stay ordinary editable flags rather
// than becoming hidden.
//
// A macro sitting at its default writes nothing at all, so a preset that
// already tuned those fields keeps its own values. Naming the macro -- typing
// `--quality medium` -- does write, which is how a preset's tuning is put back
// to stock.
//
// `written`, when given, collects the flags the macros set so that a later
// stage can treat them as explicit as well (--resume does, so that a macro
// passed on the command line still beats the checkpoint's config.json).
//
// Call this once, in the front end, after the preset and the user's flags.
inline void train_resolve_macros(TrainConfig& c,
                                 const std::set<std::string>& explicit_flags,
                                 std::set<std::string>* written = nullptr,
                                 // Pre-macro config, for a front end that
                                 // resolves again after each edit (the GUI):
                                 // a named macro first undoes an old level.
                                 const TrainConfig* base = nullptr) {
    auto put = [&](const char* key, auto& field, auto value) {
        if (explicit_flags.count(key)) return;
        field = value;
        if (written) written->insert(key);
    };
    auto restore = [&](const char* macro, const char* key, auto m) {
        if (base && explicit_flags.count(macro)) put(key, c.*m, base->*m);
    };

    // Splat budget and run length together: raising one without the other
    // just spends longer on splats that never get refined.
    const bool detail = c.quality != "medium" || explicit_flags.count("quality");
    const int full_steps = c.quality == "low" ? 15000 : c.quality == "high" ? 50000
                         : c.quality == "ultra" ? 80000 : 30000;
    if (detail)
        put("cap_max", c.cap_max, c.quality == "low" ? 200000 : c.quality == "high" ? 3000000
                                : c.quality == "ultra" ? 10000000 : 1000000);

    // A shorter run plays the same schedule faster, at rates raised to keep up.
    restore("speed", "long_axis_split_opacity_k", &TrainConfig::long_axis_split_opacity_k);
    const bool paced = c.speed != "quality" || explicit_flags.count("speed");
    const TrainSpeed pace = train_speed(c.speed);
    if (detail || paced)
        put("num_iterations", c.num_iterations,
            (int)std::lround((float)full_steps * pace.run_share));
    if (paced) {
        put("schedule_scale", c.schedule_scale, pace.schedule_scale);
        put("rate_boost", c.rate_boost, pace.rate_boost);
        put("rate_boost_steps", c.rate_boost_steps,
            (int)std::lround((float)full_steps * pace.boost_share));
        put("reset_split_parent", c.reset_split_parent, pace.reset_split_parent);
        if (c.speed != "quality")
            put("long_axis_split_opacity_k", c.long_axis_split_opacity_k,
                train_quick_split_opacity());
    }

    // Score the splat-placement error in a way that a person walking through
    // half the photos cannot dominate.
    restore("distraction_robustness", "densify_loss_map_power",
            &TrainConfig::densify_loss_map_power);
    restore("distraction_robustness", "densify_score_power",
            &TrainConfig::densify_score_power);
    restore("distraction_robustness", "ssim_lambda",
            &TrainConfig::ssim_lambda);
    restore("distraction_robustness", "densify_loss_map_mode",
            &TrainConfig::densify_loss_map_mode);
    restore("distraction_robustness", "densify_robust_edge_aware_quantile",
            &TrainConfig::densify_robust_edge_aware_quantile);
    restore("distraction_robustness", "densify_score_mode",
            &TrainConfig::densify_score_mode);
    if (c.distraction_robustness != "off") {
        put("densify_loss_map_power", c.densify_loss_map_power, 1.0f);
        put("densify_score_power", c.densify_score_power, 1.0f);
        put("ssim_lambda", c.ssim_lambda, 0.1f);
        if (c.distraction_robustness == "strong") {
            put("densify_loss_map_mode", c.densify_loss_map_mode,
                "robust_edge_aware");
            put("densify_robust_edge_aware_quantile",
                c.densify_robust_edge_aware_quantile, 0.75f);
            put("densify_score_mode", c.densify_score_mode, "median");
        }
    }

    // `basic` is the defaults below it; `accurate` adds the depth-dependent term.
    restore("calib_correction", "use_calib_warp", &TrainConfig::use_calib_warp);
    restore("calib_correction", "calib_warp_parallax", &TrainConfig::calib_warp_parallax);
    restore("calib_correction", "calib_warp_grid", &TrainConfig::calib_warp_grid);
    if (c.calib_correction != "basic" || explicit_flags.count("calib_correction")) {
        put("use_calib_warp", c.use_calib_warp, c.calib_correction != "off");
        put("calib_warp_parallax", c.calib_warp_parallax, c.calib_correction == "accurate");
        put("calib_warp_grid", c.calib_warp_grid, c.calib_correction == "accurate" ? 15 : 9);
    }

#if 0
    // Lobes take the place of the SH bands unless both are asked for. A
    // resumed run keeps its checkpoint's bands: --sb-lobes there adds lobes.
    if (c.sb_lobes > 0 && c.resume.empty()) put("sh_degree", c.sh_degree, 0);
#endif

    // Linear colour without relative SH steps: SH outruns the DC on dark
    // splats, so it takes the low rate (docs/notes/color-transfer.md).
    restore("sh_relative_step", "features_sh_lr", &TrainConfig::features_sh_lr);
    if (!c.sh_relative_step && c.splat_color_is_linear.value_or(false))
        put("features_sh_lr", c.features_sh_lr, 0.0001f);

    // Make each pixel commit to one surface, and stop view-dependent colour
    // from papering over what is left.
    restore("floater_suppression", "depth_distortion_reg",
            &TrainConfig::depth_distortion_reg);
    restore("floater_suppression", "rgb_distortion_reg",
            &TrainConfig::rgb_distortion_reg);
    restore("floater_suppression", "sh_reg",
            &TrainConfig::sh_reg);
    restore("floater_suppression", "sb_reg",
            &TrainConfig::sb_reg);
    restore("floater_suppression", "max_screen_size",
            &TrainConfig::max_screen_size);
    restore("floater_suppression", "max_screen_size_clip_hardness",
            &TrainConfig::max_screen_size_clip_hardness);
    restore("floater_suppression", "pca_reg_neighbors",
            &TrainConfig::pca_reg_neighbors);
    if (c.floater_suppression != "off") {
        const bool moderate = c.floater_suppression == "moderate";
        const bool strong = c.floater_suppression == "strong";
        put("depth_distortion_reg", c.depth_distortion_reg,
            strong ? 0.1f : moderate ? 0.03f : 0.01f);
        put("rgb_distortion_reg", c.rgb_distortion_reg,
            strong ? 0.1f : moderate ? 0.05f : 0.01f);
        put("sh_reg", c.sh_reg, strong ? 0.15f : moderate ? 0.1f : 0.067f);  // above the 0.04 default
        put("sb_reg", c.sb_reg, strong ? 0.15f : moderate ? 0.1f : 0.067f);
        put("max_screen_size", c.max_screen_size, strong || moderate ? 0.1f : 0.2f);
        put("max_screen_size_clip_hardness", c.max_screen_size_clip_hardness, strong || moderate ? 1.1f : 1.25f);
    }
    if (c.floater_suppression == "strong") {
        put("pca_reg_neighbors", c.pca_reg_neighbors, 31);
        put("pca_reg_start_iter", c.pca_reg_start_iter, 4500);
    }
}

enum class ResolvedMaskMode { Off, Ignore, Segment, SegmentAndIgnore };

// When mask_mode == "auto", preserve load_masks / apply_loss_for_mask behavior.
inline ResolvedMaskMode resolve_train_mask_mode(const TrainConfig& c) {
    if (c.mask_mode == "off") return ResolvedMaskMode::Off;
    if (c.mask_mode == "ignore") return ResolvedMaskMode::Ignore;
    if (c.mask_mode == "segment") return ResolvedMaskMode::Segment;
    if (c.mask_mode == "segment_and_ignore") return ResolvedMaskMode::SegmentAndIgnore;
    if (!c.load_masks) return ResolvedMaskMode::Off;
    return c.apply_loss_for_mask.value_or(false)
        ? ResolvedMaskMode::Segment
        : ResolvedMaskMode::Ignore;
}

inline bool train_mask_enabled(const TrainConfig& c) {
    return resolve_train_mask_mode(c) != ResolvedMaskMode::Off;
}

inline bool train_mask_applies_alpha_loss(const TrainConfig& c) {
    ResolvedMaskMode m = resolve_train_mask_mode(c);
    return m == ResolvedMaskMode::Segment || m == ResolvedMaskMode::SegmentAndIgnore;
}

inline bool train_mask_is_segment_and_ignore(const TrainConfig& c) {
    return resolve_train_mask_mode(c) == ResolvedMaskMode::SegmentAndIgnore;
}

// Whether segmented pixels keep their RGB loss, so the background trains there.
// Unset, on only for a skybox: a fixed colour can't learn, so splats would fill
// in where the mask wants empty space.
inline bool train_mask_preserves_background(const TrainConfig& c) {
    const bool skybox = c.background_mode == "skybox";
    switch (resolve_train_mask_mode(c)) {
    case ResolvedMaskMode::Segment:
        return c.preserve_background.value_or(skybox);
    case ResolvedMaskMode::SegmentAndIgnore: return c.preserve_background.value_or(skybox);
    default: return false;
    }
}

// Whether the skybox starts from the photos. Unset, only where three-class
// masks say what is sky: without them rooms and trees can color it.
inline bool train_background_from_photos(const TrainConfig& c) {
    return c.background_from_photos.value_or(train_mask_is_segment_and_ignore(c));
}

// The draw covers every pixel but segments, so with none it would leave a color
// or skybox unused: the background the user picked wins, and the draw is off.
inline bool train_suppression_applies(const TrainConfig& c, ResolvedMaskMode m) {
    return c.background_mode == "black" || m == ResolvedMaskMode::Segment ||
           m == ResolvedMaskMode::SegmentAndIgnore;
}

// background_transparency_suppression as the run uses it.
inline std::string train_background_suppression(const TrainConfig& c) {
    return train_suppression_applies(c, resolve_train_mask_mode(c))
        ? c.background_transparency_suppression : "none";
}

// What validation scores, by metrics.json's prefix. Unset, colour correction
// follows an RGB bilateral grid or PPISP, whose per-image colours a held-out
// view cannot have, and alignment follows the calibration warp.
inline std::string validation_variant(const TrainConfig& c) {
    const bool cc = c.validation_color_correct.value_or(c.use_bilateral_grid || c.use_ppisp);
    const bool al = c.validation_align.value_or(c.use_calib_warp);
    return al ? (cc ? "alcc_" : "al_") : (cc ? "cc_" : "");
}

// background_mode once also held the suppression draws, and `sh` for skybox.
inline void train_upgrade_background_mode(TrainConfig& c) {
    std::string& m = c.background_mode;
    if (m == "sh") m = "skybox";
    if (m == "noise" || m == "pseudorandom" || m == "random") {
        if (c.background_transparency_suppression == "none")
            c.background_transparency_suppression = m;
        m = "black";
    }
}
