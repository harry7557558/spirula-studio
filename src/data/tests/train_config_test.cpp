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

    for (const char* mode : {"black", "color", "skybox"})
        for (const char* mask : {"off", "ignore", "segment", "segment_and_ignore"}) {
            TrainConfig c;
            c.background_mode = mode;
            c.background_transparency_suppression = "random";
            c.mask_mode = mask;
            const bool kept = c.background_mode == "black" || train_mask_applies_alpha_loss(c);
            check((train_background_suppression(c) == "random") == kept,
                  "a color or skybox drops the transparency draw unless masks cut out segments");
        }

    for (const char* mask : {"auto", "off", "ignore", "segment", "segment_and_ignore"}) {
        TrainConfig c;
        c.background_mode = "skybox";
        c.mask_mode = mask;
        check(train_background_from_photos(c) == (c.mask_mode == "segment_and_ignore"),
              "unset, a skybox starts from the photos only with three-class masks");
        for (bool on : {false, true}) {
            c.background_from_photos = on;
            check(train_background_from_photos(c) == on, "background_from_photos: an explicit value wins");
        }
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

int main(int argc, char** argv) {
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
