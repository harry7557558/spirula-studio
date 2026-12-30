#include "app/TrainerCore.h"
#include "app/cli/TrainConfigArgs.h"
#include "config/TrainConfigJson.h"
#include "kernels/loss/PerPixelLoss.cuh"

#include <cmath>
#include <cstdio>
#include <string>

static int failures = 0;

static void check(bool ok, const char* what) {
    if (ok) return;
    std::fprintf(stderr, "FAIL: %s\n", what);
    ++failures;
}

static void presets() {
    check(spirula::train_config_error(TrainConfig{}).empty(), "default config is valid");
    for (const auto& preset : kTrainPresets) {
        TrainConfig cfg;
        check(train_apply_preset(cfg, preset.name), "built-in preset exists");
        check(spirula::train_config_error(cfg).empty(), preset.name);
    }
}

static void saved_config() {
    TrainConfig cfg;
    train_config_from_json(json_parse(R"({
        "use_bvh": false,
        "use_camera_optimizer": false,
        "deblur_training_images": false,
        "optimizer_offload": "",
        "train_frame": "points",
        "use_revised_densification": false,
        "max_batch_per_epoch": 640,
        "cache_images": "cpu",
        "num_iterations": 1234
    })"), cfg);
    check(spirula::train_config_error(cfg).empty(), "old config still loads");
    check(cfg.cache_images == "cpu" && cfg.num_iterations == 1234,
          "supported settings survive loading an old config");
    check(cfg.batch_reference == 640.0f, "the legacy batch setting loads as batch_reference");
    const JsonValue batch_only = json_parse(R"({"max_batch_per_epoch": 640})");
    check(train_config_json_has_fields(batch_only), "a legacy batch-only preset is recognized");
    train_config_from_json(json_parse(R"({"max_batch_per_epoch": 640, "batch_reference": 500.5})"), cfg);
    check(cfg.batch_reference == 500.5f, "the current batch reference takes precedence");
    check(spirula::build_step_config(cfg, {}, 0).densify.max_weight_half_life == 500.5f,
          "the batch reference sets the peak-contribution half-life");
    for (const auto& [key, value] : train_config_json_pairs(cfg)) {
        const std::string name = key;
        check(name != "use_bvh" && name != "use_camera_optimizer" &&
              name != "deblur_training_images" && name != "optimizer_offload" &&
              name != "train_frame" && name != "use_revised_densification" &&
              name != "max_batch_per_epoch",
              "retired fields are absent from saved configs");
    }

    train_config_from_json(json_parse(R"({"cache_images": "gpu"})"), cfg);
    const std::string error = spirula::train_config_error(cfg);
    check(error.find("--cache-images") != std::string::npos &&
          error.find("gpu") != std::string::npos,
          "GPU cache in a saved config is rejected with the flag and value");
    cfg.cache_images = "disk";
    check(spirula::train_config_error(cfg).empty(), "disk cache is valid");
    cfg.primitive = "unknown";
    check(!spirula::train_config_error(cfg).empty(), "unknown saved primitive is rejected");
    cfg.primitive = "3dgs";
    cfg.quantization_level = 2;
    check(!spirula::train_config_error(cfg).empty(), "quantization validation is preserved");
}

static void literal_none_options() {
    TrainConfig cli, saved;
    cli.resume = saved.resume = "checkpoint";
    cli.data_format = saved.data_format = "colmap";
    cli.background_transparency_suppression = saved.background_transparency_suppression = "noise";
    cli.background_match_luminance = saved.background_match_luminance = true;
    std::set<std::string> seen;
    const auto option = [&](const char* flag, const char* value) {
        const char* argv[] = {flag, value};
        int i = 0;
        check(spirula::train_cli::set_config_field(cli, flag, 2, argv, i, seen), flag);
    };
    option("--orientation-method", "none");
    option("--center-method", "none");
    option("--densify-loss-map-mode", "none");
    option("--background-transparency-suppression", "none");
    option("--resume", "none");
    option("--data-format", "none");
    train_config_from_json(json_parse(R"({
        "orientation_method": "none", "center_method": "none", "densify_loss_map_mode": "none",
        "background_transparency_suppression": "none", "resume": null, "data_format": ""
    })"), saved);
    check(cli.resume.empty() && saved.resume.empty(), "none clears a resume path");
    check(cli.data_format.empty() && saved.data_format.empty(), "none restores format detection");
    check(cli.background_transparency_suppression == saved.background_transparency_suppression &&
              !spirula::build_step_config(cli, {}, 0).background.match_luminance,
          "none disables background suppression settings");

    const auto transform = [](const TrainConfig& cfg) {
        const double camera[] = {1,   0,    0, 2,
                                 0, 0.8, -0.6, 3,
                                 0, 0.6,  0.8, 4};
        std::array<double, 16> t;
        dsparse::compute_normalized_transform(camera, 1, t.data(), nullptr, nullptr,
                                              cfg.orientation_method, cfg.center_method, false);
        return t;
    };
    const std::array<double, 16> identity = {1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1};
    check(transform(saved) == identity, "saved none leaves the tilted, offset camera unchanged");
    check(transform(cli) == transform(saved), "CLI and saved none produce the same camera transform");
    check(transform(TrainConfig{}) != identity, "default normalization moves the fixture");

    const auto loss = [](const TrainConfig& cfg) {
        return spirula::build_step_config(cfg, {}, 0).loss;
    };
    const auto active = loss(TrainConfig{});
    check(active.loss_map_mode != (int)DensifyLossMapMode::None && active.compute_loss_map,
          "auto computes a loss map at the test step");
    for (const auto* cfg : {&saved, &cli}) {
        try {
            const auto disabled = loss(*cfg);
            check(disabled.loss_map_mode == (int)DensifyLossMapMode::None && !disabled.compute_loss_map,
                  "none disables the densification loss map at an active step");
        } catch (const std::runtime_error& e) {
            check(false, e.what());
        }
    }

    for (const char* unset : {"None", "null", ""}) {
        cli = saved;
        option("--orientation-method", unset);
        option("--center-method", unset);
        option("--densify-loss-map-mode", unset);
        check(cli.orientation_method.empty() && cli.center_method.empty() &&
                  cli.densify_loss_map_mode.empty(), "legacy unset tokens still produce empty values");
    }
}

static void test_suppress_initial_scales() {
    ColmapPoints3D pts;
    pts.xyz = {
        0.0, 0.0, 2.0,
        0.05, 0.0, 2.0,
        -0.05, 0.0, 2.0,
        0.0, 0.05, 2.0,
        0.0, -0.05, 2.0,
        0.0, 0.0, 30.0
    };
    pts.rgb.assign(6 * 3, 200);

    TrainConfig cfg;
    cfg.cap_max = 10;
    cfg.min_init_fraction = 0.1f;
    cfg.preallocate_splat_tensors = false;
    spirula::ColorResolution color;

    cfg.suppress_initial_scales = false;
    spirula::SeedSplats s_nosupp = spirula::seed_splats(pts, cfg, color);

    PostSplitCameras post;
    post.n_post = 1;
    post.post_widths = {800};
    post.post_heights = {600};
    post.intrins = {500.f, 500.f, 400.f, 300.f};
    post.post_models = {0};
    post.viewmats = {
        1.f, 0.f, 0.f, 0.f,
        0.f, 1.f, 0.f, 0.f,
        0.f, 0.f, 1.f, 0.f,
        0.f, 0.f, 0.f, 1.f
    };

    cfg.suppress_initial_scales = true;
    spirula::SeedSplats s_supp = spirula::seed_splats(pts, cfg, color, &post);

    check(s_nosupp.num == 6 && s_supp.num == 6, "seed splats count matches");
    check(s_supp.scales[5 * 3] < s_nosupp.scales[5 * 3],
          "isolated floater scale is suppressed");
}

static void background_export_height() {
    TrainConfig cfg;
    check(cfg.background_export_height == 512, "background export defaults to 512 pixels");
    train_config_from_json(json_parse(R"({"background_export_height": 768})"), cfg);
    check(cfg.background_export_height == 768, "background export height loads from saved config");
    bool saved = false;
    for (const auto& [key, value] : train_config_json_pairs(cfg))
        if (std::string(key) == "background_export_height") saved = value == "768";
    check(saved, "background export height is serialized");
    check(cfg.background_export_y_up, "background exports Y-up by default");
    train_config_from_json(json_parse(R"({"background_export_y_up": false})"), cfg);
    check(!cfg.background_export_y_up, "training-axes background loads from saved config");
    for (int height : {1, 512, 768, 8192}) {
        cfg.background_export_height = height;
        check(spirula::train_config_error(cfg).empty(), "valid background export height accepted");
    }
    for (int height : {-1, 0, 8193, 2147483647}) {
        cfg.background_export_height = height;
        check(spirula::train_config_error(cfg).find("--background-export-height") != std::string::npos,
              "invalid background export height rejected before training");
    }
}

static void mask_mode_resolution() {
    TrainConfig cfg;
    check(cfg.mask_mode == "auto", "mask_mode defaults to auto");
    check(resolve_train_mask_mode(cfg) == ResolvedMaskMode::Ignore,
          "default auto mask_mode resolves to ignore");
    cfg.apply_loss_for_mask = true;
    check(resolve_train_mask_mode(cfg) == ResolvedMaskMode::Segment,
          "auto + apply_loss_for_mask=true resolves to segment");
    cfg.mask_mode = "segment_and_ignore";
    check(train_mask_is_segment_and_ignore(cfg) &&
          train_mask_applies_alpha_loss(cfg) &&
          train_mask_enabled(cfg),
          "explicit segment_and_ignore overrides auto flags");
    cfg.mask_mode = "ignore";
    check(!train_mask_applies_alpha_loss(cfg) &&
          train_mask_enabled(cfg),
          "explicit ignore overrides apply_loss_for_mask preset");
    cfg.mask_mode = "off";
    check(!train_mask_enabled(cfg) &&
          !train_mask_applies_alpha_loss(cfg),
          "explicit off disables masks");

    train_config_from_json(json_parse(R"({"mask_mode": "segment_and_ignore"})"), cfg);
    check(spirula::train_config_error(cfg).empty(), "segment_and_ignore loads cleanly");
    check(cfg.mask_mode == "segment_and_ignore", "mask_mode survives JSON load");
    bool saved = false;
    for (const auto& [key, value] : train_config_json_pairs(cfg))
        if (std::string(key) == "mask_mode") saved = value == "\"segment_and_ignore\"";
    check(saved, "mask_mode is serialized");

    cfg.mask_mode = "bogus";
    check(spirula::train_config_error(cfg).find("--mask-mode") != std::string::npos,
          "invalid mask_mode is rejected");
}

static void background_options() {
    TrainConfig cfg;
    check(cfg.background_mode == "black" && cfg.background_transparency_suppression == "none",
          "background defaults to black, no draw");
    const struct { const char* old_mode; const char* mode; const char* draw; } legacy[] = {
        {"sh", "skybox", "none"},       {"noise", "black", "noise"},
        {"pseudorandom", "black", "pseudorandom"}, {"random", "black", "random"},
        {"color", "color", "none"}};
    for (const auto& l : legacy) {
        TrainConfig c;
        train_config_from_json(
            json_parse(std::string("{\"background_mode\": \"") + l.old_mode + "\"}"), c);
        check(c.background_mode == l.mode && c.background_transparency_suppression == l.draw &&
                  spirula::train_config_error(c).empty(),
              "a saved background_mode from before the split still loads");
    }

    cfg.mask_mode = "ignore";
    cfg.preserve_background = true;
    check(!train_mask_preserves_background(cfg), "preserve_background: no effect in ignore mode");
    cfg.preserve_background.reset();
    cfg.mask_mode = "segment";
    check(!train_mask_preserves_background(cfg), "preserve_background: segment defaults off");
    cfg.background_mode = "skybox";
    cfg.background_transparency_suppression = "noise";
    check(train_mask_preserves_background(cfg),
          "preserve_background: segment defaults on for a skybox under a transparency draw");
    cfg.background_transparency_suppression = "none";
    check(train_mask_preserves_background(cfg),
          "preserve_background: a skybox without a transparency draw defaults on");
    cfg.mask_mode = "segment_and_ignore";
    check(train_mask_preserves_background(cfg),
          "preserve_background: segment_and_ignore defaults on for a skybox");
    for (const char* fixed : {"black", "color"}) {
        cfg.background_mode = fixed;
        check(!train_mask_preserves_background(cfg),
              "preserve_background: segment_and_ignore defaults off on a fixed background");
    }
    cfg.preserve_background = true;
    check(train_mask_preserves_background(cfg),
          "preserve_background: explicit true trains a fixed background's segments");
    cfg.background_mode = "skybox";
    cfg.preserve_background = false;
    check(!train_mask_preserves_background(cfg), "preserve_background: explicit false wins");
    cfg.mask_mode = "segment";
    cfg.preserve_background = true;
    check(train_mask_preserves_background(cfg), "preserve_background: explicit true wins");

    TrainConfig s;
    s.background_transparency_suppression = "noise";
    for (const char* bg : {"black", "color", "skybox"})
        for (const char* mode : {"auto", "ignore", "off", "segment", "segment_and_ignore"}) {
            s.background_mode = bg;
            s.mask_mode = mode;
            const bool on = std::string(bg) == "black" || std::string(mode).rfind("segment", 0) == 0;
            check(train_background_suppression(s) == (on ? "noise" : "none"),
                  "suppression: ignored on a color or skybox without segments");
        }
    s.mask_mode = "auto";
    s.apply_loss_for_mask = true;
    check(train_background_suppression(s) == "noise", "suppression: auto that cuts out keeps it");
    check(s.background_transparency_suppression == "noise", "suppression: the setting is kept");
}

static void speed_options() {
    TrainConfig cfg;
    train_resolve_macros(cfg, {});
    check(cfg.num_iterations == 30000 && cfg.schedule_scale == 1.0f && cfg.rate_boost == 1.0f,
          "speed: the default writes nothing");

    cfg.speed = "fast";
    train_resolve_macros(cfg, {"speed"});
    check(cfg.num_iterations == 3750 && cfg.schedule_scale < 0.05f && cfg.rate_boost > 1.0f &&
              cfg.rate_boost_steps == 7500 && cfg.reset_split_parent &&
              cfg.long_axis_split_opacity_k == train_quick_split_opacity(),
          "speed: fast trains an eighth of the run on the quick schedule");
    const TrainConfig once = cfg;
    train_resolve_macros(cfg, {"speed"});
    check(cfg.num_iterations == once.num_iterations && cfg.schedule_scale == once.schedule_scale,
          "speed: resolving again changes nothing");

    cfg = TrainConfig();
    cfg.speed = "balanced";
    cfg.quality = "high";
    train_resolve_macros(cfg, {"speed", "quality"});
    check(cfg.num_iterations == 12500 && cfg.cap_max == 3000000,
          "speed: the share is of the detail level's run");

    cfg = TrainConfig();
    cfg.speed = "ultrafast";
    cfg.num_iterations = 5000;
    train_resolve_macros(cfg, {"speed", "num_iterations"});
    check(cfg.num_iterations == 5000 && cfg.schedule_scale < 0.05f,
          "speed: a step count set by hand keeps the level's schedule");

    cfg.speed = "quality";
    train_resolve_macros(cfg, {"speed"});
    check(cfg.num_iterations == 30000 && cfg.schedule_scale == 1.0f && cfg.rate_boost == 1.0f &&
              cfg.rate_boost_steps == 0 && !cfg.reset_split_parent,
          "speed: naming quality puts the full run back");

    // The GUI resolves again from the config as it stood before any level.
    TrainConfig base;
    train_apply_preset(base, "synthetic");
    cfg = base;
    cfg.speed = "fast";
    train_resolve_macros(cfg, {"speed"}, nullptr, &base);
    check(cfg.long_axis_split_opacity_k == train_quick_split_opacity(),
          "speed: a level's split factor wins over the preset's");
    cfg.speed = "quality";
    train_resolve_macros(cfg, {"speed"}, nullptr, &base);
    check(cfg.long_axis_split_opacity_k == base.long_axis_split_opacity_k,
          "speed: back at quality the preset's split factor returns");

    // 100 steps a round would be 3; the floor holds it at 10, three rounds in one.
    cfg = TrainConfig();
    cfg.schedule_scale = 1.0f / 30.0f;
    const TrainConfig as_set = cfg;
    train_scale_schedule(cfg);
    check(cfg.refine_every == kMinRefineEvery && cfg.refine_start_iter == 17 &&
              cfg.refine_stop_num_iter == 83 && cfg.calib_warp_start_iter == 33 &&
              std::fabs(cfg.long_axis_split_opacity_k[2] - 500.0f) < 0.01f,
          "schedule_scale: step counts shrink with the run");
    check(std::fabs(cfg.growth_factor - std::pow(as_set.growth_factor, 3.0f)) < 1e-4f &&
              std::fabs(cfg.max_split_fraction - 0.3f) < 1e-4f,
          "schedule_scale: a floored refine interval grows by the rounds it stands for");
    check(cfg.validation_every == as_set.validation_every &&
              cfg.steps_per_save == as_set.steps_per_save,
          "schedule_scale: validation and saving keep their steps");
    train_unscale_schedule(cfg, as_set);
    check(cfg.refine_every == as_set.refine_every && cfg.growth_factor == as_set.growth_factor &&
              cfg.long_axis_split_opacity_k == as_set.long_axis_split_opacity_k,
          "schedule_scale: config.json keeps the step counts as set");

    spirula::RunState st;
    cfg = TrainConfig();
    const auto stock = spirula::build_step_config(cfg, st, 100).optim;
    cfg.rate_boost = 2.0f;
    const auto hot = spirula::build_step_config(cfg, st, 100).optim;
    check(hot.lr_means == stock.lr_means && hot.lr_scales == 2.0f * stock.lr_scales &&
              hot.lr_quats == 2.0f * stock.lr_quats && hot.lr_opacities == 4.0f * stock.lr_opacities &&
              hot.lr_features_dc == std::sqrt(2.0f) * stock.lr_features_dc,
          "rate_boost: scale, rotation and colour take it, opacity its square, position none");
    cfg.rate_boost_steps = 1000;
    const auto held = spirula::build_step_config(cfg, st, 1000).optim;
    const auto half = spirula::build_step_config(cfg, st, 1500).optim;
    const auto gone = spirula::build_step_config(cfg, st, 2000).optim;
    cfg.rate_boost = 1.0f;
    const auto plain_half = spirula::build_step_config(cfg, st, 1500).optim;
    const auto plain_held = spirula::build_step_config(cfg, st, 1000).optim;
    const auto plain_gone = spirula::build_step_config(cfg, st, 2000).optim;
    check(held.lr_scales == 2.0f * plain_held.lr_scales &&
              std::fabs(half.lr_scales - 1.5f * plain_half.lr_scales) < 1e-6f * plain_half.lr_scales &&
              gone.lr_scales == plain_gone.lr_scales && gone.lr_opacities == plain_gone.lr_opacities,
          "rate_boost_steps: the boost holds, then fades out over as many steps again");
}

static void sh_relative_step_options() {
    TrainConfig cfg;
    check(cfg.sh_relative_step, "sh_relative_step defaults on");
    cfg.sh_relative_step = false;
    train_resolve_macros(cfg, {"sh_relative_step"});
    check(cfg.features_sh_lr == TrainConfig().features_sh_lr,
          "sh_relative_step: display-encoded colour keeps its SH rate");

    TrainConfig hdr;
    train_apply_preset(hdr, "hdr");
    cfg = hdr;
    train_resolve_macros(cfg, {});
    check(cfg.sh_relative_step && cfg.features_sh_lr == hdr.features_sh_lr,
          "sh_relative_step: hdr trains with it at the preset's SH rate");
    cfg.sh_relative_step = false;
    train_resolve_macros(cfg, {"sh_relative_step"}, nullptr, &hdr);
    check(cfg.features_sh_lr == 0.0001f, "sh_relative_step: off lowers the SH rate");
    cfg.sh_relative_step = true;
    train_resolve_macros(cfg, {"sh_relative_step"}, nullptr, &hdr);
    check(cfg.features_sh_lr == hdr.features_sh_lr, "sh_relative_step: back on restores it");
    cfg.sh_relative_step = false;
    cfg.features_sh_lr = 0.0005f;
    train_resolve_macros(cfg, {"sh_relative_step", "features_sh_lr"}, nullptr, &hdr);
    check(cfg.features_sh_lr == 0.0005f, "sh_relative_step: a rate set by hand wins");

    spirula::RunState st;
    cfg = hdr;
    check(!spirula::build_step_config(cfg, st, 0).optim.sh_relative_step,
          "sh_relative_step: inert without linear splat colour");
    st.splat_linear = true;
    check(spirula::build_step_config(cfg, st, 0).optim.sh_relative_step,
          "sh_relative_step: reaches the optimizer with linear splat colour");

    // The colour trust region: wide enough at the start for a light to
    // travel stops, where it always ended by the last step.
    const float tr0 = spirula::build_step_config(cfg, st, 0).optim.eps_tr;
    const float tr1 = spirula::build_step_config(cfg, st, cfg.num_iterations).optim.eps_tr;
    check(std::fabs(tr0 / 1e-4f - 1.0f) < 1e-3f && std::fabs(tr1 / 1e-8f - 1.0f) < 1e-3f,
          "colour trust region runs from 1e-4 to 1e-8");
}

static void step_config_loss_map_gating() {
    TrainConfig cfg;
    spirula::RunState st;
    // Default stop is max(14000, 30000 - 2500) = 27500.
    const EngineStepConfig early = spirula::build_step_config(cfg, st, 0);
    const EngineStepConfig last = spirula::build_step_config(cfg, st, 27499);
    const EngineStepConfig post = spirula::build_step_config(cfg, st, 27500);
    check(early.loss.loss_map_mode != 0 && early.loss.compute_loss_map,
          "loss map active at step 0");
    check(last.loss.compute_loss_map, "loss map active on final densify step");
    check(post.loss.loss_map_mode != 0 && !post.loss.compute_loss_map,
          "loss map disabled post-densify while preserving configured mode");

    cfg.densify_learned_score = true;
    check(spirula::build_step_config(cfg, st, 27499).loss.learned_score,
          "learned score active before densify stop");
    check(!spirula::build_step_config(cfg, st, 27500).loss.learned_score,
          "learned score disabled after densify stop");
    cfg.densify_learned_score = false;

    cfg.densify_score_blend_world_grad = 0.5f;
    check(spirula::build_step_config(cfg, st, 27499).optim.write_densify_world_grad_score,
          "world-grad score active before densify stop");
    check(!spirula::build_step_config(cfg, st, 27500).optim.write_densify_world_grad_score,
          "world-grad score disabled after densify stop");

    cfg.refine_every = 0;
    check(!spirula::build_step_config(cfg, st, 0).loss.compute_loss_map &&
              !spirula::build_step_config(cfg, st, 0).optim.write_densify_world_grad_score,
          "disabled refinement skips loss map and world-grad score");
}

static void validation_and_early_stop_options() {
    TrainConfig cfg;
    check(cfg.validation_fraction == 0.0f && cfg.validation_every == 500 &&
              cfg.early_stop_patience == 5 && cfg.early_stop_metric == "psnr" &&
              cfg.early_stop_min_delta == 0.01f && cfg.early_stop_min_delta_ssim == 0.0003f &&
              cfg.early_stop_restore_best,
          "validation and early stopping defaults match expected values");

    train_config_from_json(json_parse(R"({
        "validation_fraction": 0.125,
        "validation_every": 250,
        "early_stop_patience": 3,
        "early_stop_metric": "either",
        "early_stop_min_delta": 0.05,
        "early_stop_min_delta_ssim": 0.001,
        "early_stop_restore_best": false
    })"), cfg);
    check(spirula::train_config_error(cfg).empty(), "valid validation config accepted");
    check(cfg.validation_every == 250 && cfg.early_stop_patience == 3 &&
              cfg.early_stop_metric == "either" && cfg.early_stop_min_delta_ssim == 0.001f &&
              !cfg.early_stop_restore_best,
          "validation settings survive JSON load");

    cfg.validation_every = 0;
    cfg.early_stop_patience = 0;
    cfg.early_stop_min_delta = 0.0f;
    check(spirula::train_config_error(cfg).empty(), "zero disable thresholds accepted");

    cfg.validation_fraction = -0.1f;
    check(spirula::train_config_error(cfg).find("--validation-fraction") != std::string::npos,
          "negative validation_fraction rejected");
    cfg.validation_fraction = 1.0f;
    check(spirula::train_config_error(cfg).find("--validation-fraction") != std::string::npos,
          "validation_fraction >= 1 rejected");
    cfg.validation_fraction = 0.1f;

    cfg.validation_every = -1;
    check(spirula::train_config_error(cfg).find("--validation-every") != std::string::npos,
          "negative validation_every rejected");
    cfg.validation_every = 500;

    cfg.early_stop_patience = -1;
    check(spirula::train_config_error(cfg).find("--early-stop-patience") != std::string::npos,
          "negative early_stop_patience rejected");
    cfg.early_stop_patience = 5;

    cfg.early_stop_min_delta = -0.01f;
    check(spirula::train_config_error(cfg).find("--early-stop-min-delta") != std::string::npos,
          "negative early_stop_min_delta rejected");
    cfg.early_stop_min_delta = 0.01f;

    cfg.early_stop_min_delta_ssim = -0.001f;
    check(spirula::train_config_error(cfg).find("--early-stop-min-delta-ssim") != std::string::npos,
          "negative early_stop_min_delta_ssim rejected");
    cfg.early_stop_min_delta_ssim = 0.0003f;

    cfg.early_stop_metric = "lpips";
    check(spirula::train_config_error(cfg).find("--early-stop-metric") != std::string::npos,
          "unknown early_stop_metric rejected");
}

static void instant_fisheye() {
    ParsedDataset ds;
    ds.num_cameras = 2;
    ds.camera_models = {int(CameraModelType::FISHEYE), int(CameraModelType::PINHOLE)};
    ds.camera_distortions = {int(CameraDistortionType::ThinPrism), int(CameraDistortionType::None)};
    ds.widths = ds.heights = {960, 480};
    ds.intrins = {260,260,479,481, 400,400,240,240};
    ds.dist_coeffs.assign(2 * kCameraDistortionParams, 0.f);
    ds.dist_coeffs[0] = .08f;
    ds.dist_coeffs[6] = .003f;
    ds.c2w = {1,0,0,1, 0,1,0,2, 0,0,1,3, 1,0,0,4, 0,1,0,5, 0,0,1,6};
    TrainConfig cfg;
    check(!spirula::resolve_training_cameras(cfg, ds).any_warp, "Standard can train the original fisheye");
    cfg.training_strategy = "instantgs";
    cfg.warp_to_pinhole = false;
    cfg.warp_face_fit = "per-face";
    const auto native = spirula::resolve_training_cameras(cfg, ds);
    check(!native.any_warp && !cfg.warp_to_pinhole && native.n_post == 2 &&
          native.post_models == ds.camera_models && native.dist_coeffs == ds.dist_coeffs &&
          native.post_distortions == ds.camera_distortions && native.intrins == ds.intrins,
          "InstantGS preserves native fisheye calibration");
    using Schedule = spirula::InstantSchedule;
    cfg.num_iterations = 1000;
    const Schedule plan(cfg.training_strategy, cfg.num_iterations);
    check(spirula::resolution_setpoints(cfg, 3840) == Schedule::Stages{{0,4},{400,2},{600,1}},
          "native fisheye uses the InstantGS resolution stages");
    check(plan.batches(240, cfg.max_train_batch_size, native.any_warp, 1) == Schedule::Stages{{0,1}},
          "native fisheye follows the small dataset batch schedule");
    cfg.progressive_resolution = false;
    check(spirula::resolution_setpoints(cfg, 3840).empty(), "explicit fixed resolution still works");
    cfg.progressive_resolution.reset();
    cfg.warp_to_pinhole = true;
    const auto post = spirula::resolve_training_cameras(cfg, ds);
    check(cfg.warp_to_pinhole && cfg.warp_face_fit == "uniform" && post.any_fov_mask &&
          post.K_per_camera == std::vector<int32_t>{5,1} && post.n_post == 6 &&
          post.input_dist_coeffs == ds.dist_coeffs, "InstantGS splits only the wide lens and retains calibration");
    for (int j = 0; j < post.K_per_camera[0]; ++j)
        check(post.post_widths[j] == post.post_widths[0] && post.post_heights[j] == post.post_heights[0] &&
              post.post_models[j] == int(CameraModelType::PINHOLE) &&
              post.post_distortions[j] == int(CameraDistortionType::None) &&
              post.c2w_flip[j*12+3] == 1 && post.c2w_flip[j*12+7] == 2 && post.c2w_flip[j*12+11] == 3,
              "uniform pinhole faces share the original optical center");
    ds.camera_distortions[1] = int(CameraDistortionType::OpenCV);
    bool rejected = false;
    try { spirula::resolve_training_cameras(cfg, ds); } catch (const std::runtime_error&) { rejected = true; }
    check(rejected, "do not silently drop residual lens distortion");
}

static void instant_strategy() {
    TrainConfig cfg, base;
    cfg.training_strategy = "instantgs";
    cfg.ssim_lambda = 0.37f;
    train_resolve_macros(cfg, {"training_strategy"}, nullptr, &base);
    check(cfg.num_iterations == 1000 && !cfg.split_batch, "InstantGS schedule defaults");
    TrainConfig paced = cfg;
    paced.speed = "fast";
    train_resolve_macros(paced, {"training_strategy", "speed"});
    check(paced.num_iterations == 1000, "speed preserves the InstantGS run length");
    paced.num_iterations = 30000;
    train_resolve_macros(paced, {"training_strategy", "speed", "num_iterations"});
    check(paced.num_iterations == 30000, "speed preserves explicit InstantGS steps");
    check(cfg.max_world_size == base.max_world_size, "shared scale bound");
    cfg.max_world_size = 0.007f;
    train_resolve_macros(cfg, {"training_strategy", "max_world_size"}, nullptr, &base);
    check(cfg.max_world_size == 0.007f, "preserve explicit scale bound");
    check(cfg.ssim_lambda == 0.37f, "loss weights preserved");
    spirula::RunState st;
    const auto step = spirula::build_step_config(cfg, st, 0);
    check(!step.loss.compute_loss_map && step.loss.w_ssim == cfg.ssim_lambda,
          "keep image loss without standard placement scoring");
    const spirula::InstantSchedule schedule(cfg.training_strategy, cfg.num_iterations);
    check(schedule.resolution(512) == spirula::InstantSchedule::Stages{{0,4},{400,2},{600,1}},
          "InstantGS resolution milestones");
    check(schedule.batches(500, 3, false, 10) == spirula::InstantSchedule::Stages{{0,3}},
          "batch milestones respect user cap");
    using Schedule = spirula::InstantSchedule;
    const Schedule detail("instantgs", 100000);
    check(Schedule::use_ssim3(6999, 10000) && !Schedule::use_ssim3(7000, 10000) &&
          Schedule::use_ssim3(69999, 100000) && !Schedule::use_ssim3(70000, 100000) &&
          !Schedule::use_ssim3(0, 1) && !Schedule::use_ssim3(7, 11),
          "InstantGS SSIM switches at floor(70% of optimizer steps)");
    check(detail.resolution(512) == Schedule::Stages{{0,4},{20000,2},{35000,1}} &&
          detail.batches(11622, 0, false, 15) == Schedule::Stages{{0,15}} &&
          detail.batches(11622, 0, false, 15, true) == Schedule::Stages{{0,15}} &&
          detail.batches(11622, -1, false, 15) == Schedule::Stages{{0,15}} &&
          detail.batches(11622, 15, false, 15) == Schedule::Stages{{0,15}} &&
          detail.batches(11622, 6, false, 15) == Schedule::Stages{{0,6}},
          "logical training batch follows epoch coverage and explicit limits");
    check(detail.batches(11622, 1, false, 1, false, true) == Schedule::Stages{{0,1}} &&
          detail.batches(11622, 0, false, 15, false, true) == Schedule::Stages{{0,4},{35000,3},{60000,2}} &&
          detail.batches(11622, 0, false, 15, true, true) == Schedule::Stages{{0,4},{20000,3},{60000,2}} &&
          Schedule("instantgs",10000).batches(11622, 0, false, 15, false, true) == Schedule::Stages{{0,8}},
          "opt-in smaller batches retain the stage coverage budget");
    const Schedule wide("instantgs", 10000);
    {
        auto native = cfg;
        native.num_iterations = 10000;
        const auto stages = [&](int side, int epoch) {
            return spirula::resolution_setpoints(native, side, epoch);
        };
        check(stages(3840,240) == Schedule::Stages{{0,4},{3000,3},{5000,2},{8000,1}} &&
              stages(3840,400).back().first == 6800, "large native fisheye reserves full-size passes");
        check(stages(3840,501) == wide.resolution(3840) && stages(2048,240) == wide.resolution(2048) &&
              stages(3840,0) == wide.resolution(3840), "keep ordinary stages without enough coverage");
        native.progressive_resolution_schedule = "0:4,2000:2,3500:1";
        check(stages(3840,240) == wide.resolution(3840), "explicit stages take priority");
        native.progressive_resolution = false;
        check(stages(3840,240).empty(), "fixed resolution takes priority");
    }
    check(wide.batches(240, -1, false, 1, true) == Schedule::Stages{{0,1}} &&
          wide.batches(240, -1, true, 1, true) == Schedule::Stages{{0,1}} &&
          wide.batches(240, 1, false, 1, true) == Schedule::Stages{{0,1}} &&
          wide.batches(2400, -1, false, 3, true) == Schedule::Stages{{0,3}} &&
          schedule.batches(240, -1, false, 1, true) == Schedule::Stages{{0,1}},
          "native fisheye follows the Standard epoch budget");
    constexpr uint64_t gib = 1ull << 30;
    check(Schedule::projection_batch_limit(8000000) == 8 &&
          Schedule::projection_batch_limit(8000000, 32ull << 20) == 1 &&
          Schedule::projection_batch_limit(8000000, 96000000) == 3 &&
          Schedule::projection_batch_limit(2000000, 32ull << 20) == 4 &&
          Schedule::projection_batch_limit(1000000) == 8 &&
          Schedule::projection_batch_limit(20000000) == 3, "projection slot budget");
    check(Schedule::memory_batch_limit(30*gib, 8000000, 0, 640*1108, 15) == 8 &&
          Schedule::memory_batch_limit(18*gib, 8000000, 0, 640*1108, 15) == 2 &&
          Schedule::memory_batch_limit(18*gib, 8000000, 0, 640*1108) == 3 &&
          Schedule::memory_batch_limit(19*gib, 8000000, 0, 640*1108) == 4 &&
          Schedule::memory_batch_limit(30*gib, 8000000, 0, 640*1108) == 8 &&
          Schedule::memory_batch_limit(18*gib, 2000000, 0, 320*554) == 8 &&
          Schedule::memory_batch_limit(18*gib, 8000000, 3, 640*1108) < 4 &&
          Schedule::memory_batch_limit(0, 8000000, 0, 640*1108) == 1,
          "InstantGS peak estimate limits batch storage");
    const int pass = Schedule::memory_batch_limit(30*gib, 8000000, 0, 640*1108, 17);
    check(Schedule::aligned_batch(17, pass) == 16 &&
          Schedule::aligned_batch(25, pass) == 24 &&
          Schedule::aligned_batch(9, pass) == 8 &&
          Schedule::aligned_batch(13, 6) == 12 &&
          Schedule::aligned_batch(17, 4) == 16 &&
          Schedule::aligned_batch(17, 3) == 17,
          "InstantGS alignment follows the actual pass limit");
    for (int width = 1; width <= 8; ++width) {
        for (int target = 1; target <= 32; ++target) {
            const int batch = Schedule::aligned_batch(target, width);
            check(batch == target || (width > 1 && batch == target-1 && batch > 0 && batch % width == 0),
                  "alignment preserves coverage within one camera");
            check(width == 1 || batch <= width || batch % width != 1,
                  "automatic batches avoid a single-camera tail");
        }
    }
    check(detail.batches(2400, -1, false, 3) == Schedule::Stages{{0,3}} &&
          detail.batches(120, -1, false, 1) == Schedule::Stages{{0,1}},
          "long schedules keep the Standard batch size");
    check(detail.batches(11622, 3, false, 15) == Schedule::Stages{{0,3}} &&
          detail.batches(11622, -1, true, 14) == Schedule::Stages{{0,1}} &&
          detail.batches(2, -1, false, 14) == Schedule::Stages{{0,2}},
          "respect camera, warp and user batch limits");
    check(detail.frequency_period() == 40 && detail.structure_end() > detail.full_resolution(),
          "structure samples include full resolution");
    check(detail.split_end() == 97500 && detail.ema_start() == 98000 &&
          !detail.axis_split(500,100,500) && detail.axis_split(600,100,500) &&
          detail.axis_split(97400,100,500) && !detail.axis_split(97500,100,500) &&
          !detail.axis_split(600,0,500) && detail.axis_split(640,80,500),
          "split after final opacity prune and stop before EMA");
    check(Schedule::budget_pressure(400, 1000) == 0 && Schedule::budget_pressure(900, 1000) == .5 &&
          Schedule::budget_pressure(1000, 1000) == 1, "pressure increases near the splat cap");
    check(schedule.split_end() == 700 && schedule.ema_start() == 750 && schedule.frequency_period() == 20,
          "preserve short InstantGS schedule");
    check(spirula::scheduled_sh_degree(349, 0, train_sh_steps(cfg)) == 1 &&
          spirula::scheduled_sh_degree(350, 0, train_sh_steps(cfg)) == 2, "SH milestones");
    TrainConfig legacy;
    train_config_from_json(json_parse(R"({"training_strategy":"instantgs_quality","num_iterations":1600})"), legacy);
    check(legacy.training_strategy == "instantgs" && legacy.num_iterations == 1600, "upgrade saved strategy");
    const char* args[] = {"--training-strategy", "instantgs_quality"};
    int index = 0;
    std::set<std::string> seen;
    check(spirula::train_cli::set_config_field(cfg, args[0], 2, args, index, seen) &&
          cfg.training_strategy == "instantgs", "upgrade legacy CLI strategy");
    for (const auto* strategy : {"standard", "instantgs"}) {
        TrainConfig sh;
        sh.training_strategy = strategy;
        train_resolve_macros(sh, {"training_strategy"}, nullptr, &base);
        if (sh.training_strategy != "standard" && engine_instant_available()) {
            sh.num_iterations = 0;
            check(!spirula::train_config_error(sh).empty(), "reject empty InstantGS schedule");
            sh.num_iterations = 100000;
            check(spirula::train_config_error(sh).empty(), "accept 100k InstantGS steps");
            auto warm = sh;
            warm.init_ply = "gaussians.ply";
            check(spirula::train_config_error(warm).empty() &&
                  spirula::scheduled_sh_degree(0, 0, train_sh_steps(warm)) == 3,
                  "InstantGS starts with all imported SH bands");
            warm.roi_region = "off";
            check(spirula::train_config_error(warm).empty(), "accept saved disabled ROI for InstantGS");
            warm.roi_region = "region.json";
            check(!spirula::train_config_error(warm).empty(), "InstantGS still rejects an active ROI");
            warm.roi_region.clear();
            warm.init_ply_add_points = true;
            check(spirula::train_config_error(warm).empty(), "InstantGS accepts mixed PLY and point seeds");
            warm.resume = "checkpoint";
            check(!spirula::train_config_error(warm).empty(), "InstantGS still rejects resume");
        }
        for (int degree = 0; degree <= 4; ++degree) {
            sh.sh_degree = degree;
            const bool valid = sh.training_strategy == "standard" ||
                (engine_instant_available() && degree <= 3);
            check(spirula::train_config_error(sh).empty() == valid, "strategy-specific SH degrees");
        }
    }
    cfg.num_iterations = 777;
    train_resolve_macros(cfg, {"num_iterations"});
    check(cfg.num_iterations == 777, "explicit steps override strategy");
    cfg.training_strategy = "standard";
    train_resolve_macros(cfg, {"training_strategy"}, nullptr, &base);
    check(cfg.num_iterations == base.num_iterations && cfg.split_batch == base.split_batch &&
          cfg.quantization_level == base.quantization_level, "switching back restores strategy defaults");
    check(cfg.max_world_size == 0.007f, "switching strategies leaves the shared scale bound alone");
}

int main(int argc, char** argv) {
    instant_strategy();
    instant_fisheye();
    literal_none_options();
    if (argc == 2 && std::string(argv[1]) == "--literal-none") {
        if (failures) return 1;
        std::puts("train_config_test: literal none OK");
        return 0;
    }
    presets();
    background_options();
    saved_config();
    test_suppress_initial_scales();
    background_export_height();
    mask_mode_resolution();
    speed_options();
    sh_relative_step_options();
    step_config_loss_map_gating();
    validation_and_early_stop_options();
    if (failures) return 1;
    std::puts("train_config_test: OK");
    return 0;
}
