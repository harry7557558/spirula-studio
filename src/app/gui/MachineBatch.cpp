#include "app/gui/Machines.h"

#include "app/AppPaths.h"
#include "app/cluster/Application.h"
#include "app/cluster/PlacementText.h"
#include "app/cluster/Training.h"
#ifdef SS_TOOL_SFM
#include "app/gui/MachineCapture.h"
#endif
#include "app/gui/ModelCache.h"
#include "app/gui/SfmOptions.h"
#include "app/gui/Ui.h"
#include "core/Ascii.h"
#include "core/AtomicFile.h"
#include "data/JsonField.h"
#include "i18n/TimeFormat.h"
#include "i18n/catalog/ClusterCli.h"
#include "i18n/catalog/ClusterMachines.h"
#include "i18n/catalog/Dataset.h"
#include "i18n/catalog/Gui.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <filesystem>
#include <set>
#include <stdexcept>
#include <string_view>
#include <type_traits>
#include <utility>

namespace gui {
namespace fs = std::filesystem;
namespace msg = spirula::i18n::msg::gui;
namespace dmsg = spirula::i18n::msg::dataset;
using machine_ui::byte_size;
using machine_ui::field;
using spirula::i18n::format_duration_coarse;

namespace {

std::string row_prefix(std::size_t index) { return "row_" + std::to_string(index + 1) + "_run_"; }

fs::path absolute_folder(const std::string& value) {
    auto path = fs::absolute(fs::u8path(value)).lexically_normal();
    if (!path.has_filename() && path != path.root_path()) path = path.parent_path();
    return path;
}

bool inside(const fs::path& path, const fs::path& root) {
    const auto relative = path.lexically_relative(root);
    return !relative.empty() && *relative.begin() != "..";
}

[[noreturn]] void unsupported_setting(std::string_view key) {
    throw std::runtime_error(spirula::i18n::format(msg::machine_prepare_setting, {std::string(key)}));
}

std::string local_model(const std::string& model) {
    return fs::is_regular_file(fs::u8path(model)) ? absolute_folder(model).u8string() : model;
}

bool preset_needs_native_ingest(const BatchRow& row, const DatasetSettings& settings, bool clips) {
    const auto values = json_parse(dataset_settings_json(settings));
    const auto defaults = json_parse(dataset_settings_json(DatasetSettings{}));
    for (std::size_t i = 0; i < values.obj.size(); ++i) {
        const auto& [key, value] = values.obj[i];
        const std::string_view k(key);
        const auto begins = [k](std::string_view prefix) { return k.substr(0, prefix.size()) == prefix; };
        // Frozen defaults and inactive controls do not ask for work. The
        // coordinator always writes new outputs and owns the staging lifetime.
        if (begins("colmap_") || begins("dense_") || k == "resume" ||
            k == "sfm_subprocess" || k == "mask_features" || k == "sfm_options" ||
            k == "sfm_camera_model" || k == "sfm_pairs" || k == "sfm_init_focal_px" ||
            k == "image_gamut" || k == "image_is_linear" || k == "mask_enable" ||
            k == "sfm_videos_in_order" || k == "geometry_enable")
            continue;
        if (begins("geometry_") && (!settings.sfm.geometry.enable || k == "geometry_model" ||
            k == "geometry_want_normal" || k == "geometry_want_depth" || k == "geometry_max_size" ||
            k == "geometry_num_tokens" || k == "geometry_overwrite"))
            continue;
        if (begins("mask_") && k != "mask_border" && k != "mask_frame_shapes" &&
            (!settings.sfm.prep.mask_enable || k == "mask_model" || k == "mask_prompt" ||
             k == "mask_text_detector" || k == "mask_box_threshold" ||
             k == "mask_classes" || k == "mask_feature_classes"))
            continue;
        // The native frame plan gives each distributed clip its own stride and sharpness window.
        if (k == "video_fps" || k == "sharp_window") continue;
        const bool video_control = k == "adaptive_fps" || k == "adaptive_range" ||
            k == "sync_tracks" || k == "max_frames" || k == "auto_rotate" || k == "force_external_decode";
        if (!clips && video_control) continue;
        if ((k == "sfm_overlap" && !sequential_pairing(settings.sfm)) ||
            (k == "sfm_loop_closure" && !sequential_pairing(settings.sfm)))
            continue;
        JsonWriter actual(false), stock(false);
        json_write(actual, value);
        json_write(stock, defaults.obj[i].second);
        if (actual.str() == stock.str()) continue;
        if (clips && (video_control || begins("track_") || begins("blur_") || begins("mask_") ||
                      k == "skip_blurry" || k == "similar_bits" || k == "keep_skipped"))
            return true;
        unsupported_setting(k);
    }

    if (!row.dataset_preset.path.empty()) {
        // External presets are sanitized by the shared loader. Do not turn
        // discarded extra flags or a different checkpoint into a silent run.
        PresetHeader header;
        const auto raw = read_preset_file(row.dataset_preset.path, PresetKind::Dataset, header);
        const auto& preset = field(raw, "settings");
        if (!field(preset, "sfm_extra_args").str.empty()) unsupported_setting("sfm_extra_args");
        if (settings.sfm.geometry.enable) {
            const auto* model = preset.find("geometry_model");
            if (model && model->str != settings.sfm.geometry.model)
                unsupported_setting("geometry_model");
        }
    }
    return false;
}

struct ClipSelection {
    int skip, keep;
};

void write_raw_prepare(JsonWriter& json, DatasetSettings& settings, const fs::path& root,
                       const std::vector<ClipSelection>& clips, bool photos) {
    auto& sfm = settings.sfm;
    auto& prep = sfm.prep;
    // Match the image-relative names used by the coordinator.
    std::size_t clip_index = 0;
    for (auto& in : prep.inputs)
        in.subdir = in.is_video ? "clip" + std::to_string(clip_index++) : "";
    if (prep.mask_enable) json.field("mask_features", sfm.mask_features);
    prep.image_gamut = sfm.image_gamut;
    prep.image_is_linear = sfm.image_is_linear;
    auto colors = source_colors(prep);
    if (!sfm.image_gamut.empty() || sfm.image_is_linear)
        colors.try_emplace(".", spirula::ImageColor{sfm.image_gamut, sfm.image_is_linear});

    int max_features = 4096;
    const std::string_view feature_count = sfm_feature_count_flag(sfm.features);
    for (const auto& [key, value] : sfm.options) {
        if (key != feature_count) unsupported_setting(key);
        const auto end = value.data() + value.size();
        const auto parsed = std::from_chars(value.data(), end, max_features);
        if (parsed.ec != std::errc{} || parsed.ptr != end ||
            max_features < 128 || max_features > 1000000)
            unsupported_setting(key);
    }
    if (!std::isfinite(sfm.init_focal_px) || sfm.init_focal_px < 0 || sfm.init_focal_px > 1000000)
        unsupported_setting("sfm_init_focal_px");
    const int pairs = sfm_pairs(sfm.pairs);
    json.field("max_features", max_features)
        .field("pairs", pairs == kPairsPrefilter ? kSfmPairs[0] : kSfmPairs[pairs])
        .field("focal", sfm.init_focal_px).field("camera_model", sfm.camera_model)
        .field_raw("image_colors", spirula::write_image_colors(colors));

#ifdef SS_TOOL_SFM
    const auto append_member = [&](std::string& spec, bool& first, const std::string& prefix) {
        if (prefix.find_first_of(",=:") != std::string::npos) unsupported_setting("rigs / sequences");
        if (!first) spec += ',';
        spec += prefix.empty() ? "." : prefix;
        first = false;
    };
    json.key("rigs").array();
    for (const auto& rig : SfmRunner::build_rigs(prep)) {
        std::string spec = rig.kind.empty() ? "" : rig.kind + "=";
        bool first = true;
        for (const auto& member : rig.members) append_member(spec, first, member.prefix);
        json.value(spec);
    }
    json.end().key("sequences").array();
    for (const auto& sequence : SfmRunner::build_sequences(sfm)) {
        std::string spec;
        bool first = true;
        for (const auto& member : sequence.members) append_member(spec, first, member);
        json.value(spec);
    }
    json.end();
#else
    if (settings.videos_in_order) unsupported_setting("sfm_videos_in_order");
    json.field_raw("rigs", "[]").field_raw("sequences", "[]");
#endif
    if (prep.mask_enable) {
        if (settings.mask.prompt.find_first_not_of(" \t\r\n") == std::string::npos)
            throw std::runtime_error(msg::chk_mask_no_prompt.get());
        const auto& model = settings.mask_model_id;
        const auto* entry = find_model(model);
        if (!(entry && entry->kind == MaskModelKind::Sam && entry->text_prompts) &&
            !fs::is_regular_file(fs::u8path(model)))
            unsupported_setting("mask_model");
        json.key("masks").object().field("model", local_model(model))
            .field("text", settings.mask.prompt).end();
    }
    if (!clips.empty()) {
        if (photos) json.field("photos", true);
        json.key("clips").array();
        clip_index = 0;
        for (const auto& in : prep.inputs) {
            if (!in.is_video) continue;
            const auto& selection = clips[clip_index++];
            json.object().field("path", absolute_folder(in.path).lexically_relative(root).generic_u8string())
                .field("skip", selection.skip).field("keep", selection.keep).end();
        }
        json.end();
    }
}

bool needs_native_ingest(const BatchRow& row, const DatasetSettings& settings, std::vector<ClipSelection>& clips) {
    const auto& sfm = settings.sfm;
    const auto& prep = sfm.prep;
    const bool no_prompt = !prep.mask_enable || settings.mask.prompt.find_first_not_of(" \t\r\n") == std::string::npos;
    std::size_t videos = 0;
    for (const auto& in : prep.inputs) {
        if (in.is_video) ++videos;
        if ((in.is_video && (no_prompt || in.video_tracks > 1 || in.rig != kRigNone ||
                             in.clipped() || in.active_lens >= 0 || !in.lut.empty())) ||
            in.heif || in.pano360.valid() || in.pano360_unsupported || in.packed_lenses >= 2 ||
            !in.lut_detected.empty() || !in.mask_dir.empty() ||
            (!in.camera_model.empty() && in.camera_model != sfm.camera_model) ||
            in.focal_factor != 0 || !in.lens_priors.empty())
            return true;
        for (const auto& camera : in.subcameras)
            if ((in.is_video && camera.rig != kRigNone) ||
                (!camera.camera_model.empty() && camera.camera_model != sfm.camera_model) ||
                camera.focal_factor != 0 || !camera.lens_prior.empty())
                return true;
    }
    if (preset_needs_native_ingest(row, settings, videos != 0)) return true;
    if (!videos) return false;
#ifdef SS_TOOL_SFM
    clips.reserve(videos);
    for (const auto& in : prep.inputs) {
        if (!in.is_video) continue;
        std::string error;
        ClipSelection selection{};
        if (!machine_clip_selection(prep, in, selection.skip, selection.keep, error)) {
            if (!error.empty()) throw std::runtime_error(error);
            return true;
        }
        clips.push_back(selection);
    }
    return false;
#else
    return true;
#endif
}

std::string prepare_json(const BatchRow& row, fs::path& root, fs::path& out) {
    std::vector<fs::path> captures, scans;
    std::set<fs::path> seen;
    fs::path photos;
    bool native = false;
    for (const auto& value : row.sources) {
        if (value.empty()) throw std::runtime_error(msg::machine_prepare_sources.get());
        auto path = absolute_folder(value);
        if (!seen.insert(path).second) throw std::runtime_error(msg::machine_prepare_sources.get());
        const bool dir = fs::is_directory(path);
        if (!dir && !fs::is_regular_file(path))
            throw std::runtime_error(spirula::i18n::format(msg::chk_source_missing, {value}));
        if (root.empty()) root = dir ? path : path.parent_path();
        while (!inside(path, root) && root.has_relative_path()) root = root.parent_path();
        if (!inside(path, root)) throw std::runtime_error(msg::machine_prepare_sources.get());

        const auto ext = spirula::ascii_lower(path.extension().u8string());
        if (!dir && (ext == ".e57" || ext == ".las" || ext == ".ply")) {
            scans.push_back(std::move(path));
            continue;
        }
        if (is_bag_path(path.u8string())) {
            native = true;
        } else if (dir) {
            if (!folder_has_images(path.u8string()))
                throw std::runtime_error(spirula::i18n::format(msg::chk_source_no_images, {value}));
            if (!photos.empty()) native = true;
            photos = path;
        } else if (!is_video_path(path.u8string())) {
            throw std::runtime_error(spirula::i18n::format(msg::chk_source_unsupported, {value}));
        }
        captures.push_back(std::move(path));
    }
    if (captures.empty()) throw std::runtime_error(msg::machine_prepare_sources.get());

    // An existing workspace is only a preflight input. Never write results into it.
    const auto dataset = row.dataset.empty() ? fs::path{} : absolute_folder(row.dataset);
    const bool workspace = !dataset.empty() && fs::is_directory(dataset);
    native |= workspace || !scans.empty() || (!photos.empty() && photos != root);
    out = !row.output_dir.empty() ? absolute_folder(row.output_dir) :
          !dataset.empty() && !workspace ? dataset : root.parent_path() / "cluster-results";
    const auto destination = fs::weakly_canonical(out);
    const auto overlaps = [&](const fs::path& input) {
        const auto source = fs::weakly_canonical(input);
        return inside(destination, source) || inside(source, destination);
    };
    if ((!dataset.empty() && (workspace ? overlaps(dataset) : dataset != out)) ||
        std::any_of(seen.begin(), seen.end(), overlaps))
        throw std::runtime_error(msg::machine_prepare_output.get());

    const auto& choice = row.dataset_preset;
    const auto preset = !choice.path.empty() ? absolute_folder(choice.path).u8string() :
                        choice.name.empty() ? std::string("general") : choice.name;
    DatasetSettings settings;
    std::vector<ClipSelection> clips;
    if (native) {
        // The native child owns the probes, including the potentially large bag scan.
        if (!choice.path.empty()) settings = load_dataset_preset(preset).s;
        else if (!dataset_apply_preset(settings, preset))
            throw std::runtime_error(spirula::i18n::format(msg::chk_preset_unknown, {preset}));
    } else {
        std::vector<PrepInput> sources;
        std::string local_workspace, error;
        if (!batch_build_dataset_job(row, "ffmpeg", sources, settings, local_workspace, error))
            throw std::runtime_error(error);
        settings.sfm.prep.inputs = std::move(sources);
        native = needs_native_ingest(row, settings, clips);
    }

    JsonWriter json(false);
    json.object().field("pieces", 8);
    if (native) {
        json.key("native").object().key("sources").array();
        for (const auto& path : captures) json.value(path.u8string());
        json.end().field("preset", preset);
        if (workspace) json.field("workspace", dataset.u8string());
        if (!scans.empty()) {
            json.key("scans").array();
            for (const auto& path : scans) json.value(path.u8string());
            json.end();
        }
        json.end();
    } else {
        if (overlaps(root)) throw std::runtime_error(msg::machine_prepare_output.get());
        write_raw_prepare(json, settings, root, clips, photos == root);
    }
    const auto& geometry = settings.sfm.geometry;
    if (geometry.enable) {
        if (geometry_kinds(geometry).empty()) unsupported_setting("geometry_want_depth / geometry_want_normal");
        if (geometry.num_tokens < 1 || geometry.num_tokens > 65535) unsupported_setting("geometry_num_tokens");
        if (!geometry_file_missing(geometry.model).empty()) unsupported_setting("geometry_model");
        json.key("geometry").object().field("model", local_model(geometry.model))
            .field("depth", geometry.want_depth).field("normal", geometry.want_normal)
            .field("max_size", geometry.max_size).field("num_tokens", geometry.num_tokens).end();
    }
    return json.end().str();
}

// Resolve the very same presets, config.json files, macros and typed overrides
// as the local queue. A generated job has one data root and one results root.
std::string batch_json(const std::vector<BatchRow>& rows, int split_parts) {
    const TrainConfig base;
    fs::path dataset, output;
    std::string prepare;
    JsonWriter json;
    json.object().key("runs").array();
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const auto& row = rows[i];
        if (!row.enabled) continue;
        const bool makes_dataset = row.does(BatchStage::Dataset), trains = row.does(BatchStage::Train);
        if ((!makes_dataset && (!trains || row.dataset.empty())) ||
            row.does(BatchStage::Mesh) || row.does(BatchStage::Merge))
            throw std::runtime_error(msg::machine_checked_kind.get());
        if (!dataset.empty() && makes_dataset != !prepare.empty())
            throw std::runtime_error(msg::machine_one_prepare.get());
        fs::path root, out;
        if (makes_dataset) {
            auto settings = prepare_json(row, root, out);
            if (!prepare.empty() && settings != prepare)
                throw std::runtime_error(msg::machine_one_prepare.get());
            prepare = std::move(settings);
        } else {
            root = absolute_folder(row.dataset);
            out = row.output_dir.empty() ? root.parent_path() / "cluster-results" : absolute_folder(row.output_dir);
        }
        if (!dataset.empty() && (root != dataset || output != out))
            throw std::runtime_error(msg::machine_one_root.get());
        dataset = root;
        output = out;
        if (!trains) continue;
        for (int v = 0; v < batch_num_runs(row); ++v) {
            TrainConfig cfg;
            std::string preset, error;
            std::set<std::string> touched;
            if (!batch_build_train_config(row, v, makes_dataset ? root.u8string() : row.dataset, row.image_dir, row.mask_dir,
                                          row.mask_flipped, cfg, preset, error, &touched))
                throw std::runtime_error(error);
            if (split_parts && (!cfg.partition.empty() || cfg.partition_part != -1))
                throw std::runtime_error(msg::machine_split_run.get());
            json.object().field("id", row_prefix(i) + std::to_string(v + 1)).key("config").object();
            // Local execution context is never part of the transferred settings.
            // Keep explicitly touched defaults: a quality macro must not undo one.
            const auto setting = [&](const char* key, const auto& value, const auto& stock, const char* choices) {
                const std::string_view k(key);
                // Both infinite defaults are implicit: submitted JSON requires finite numbers.
                if (value == stock && (!touched.count(key) || k == "max_world_size" || k == "outlier_threshold"))
                    return;
                if (spirula::cluster::node_owned_training_setting(k)) return;
                if constexpr (std::is_same_v<std::decay_t<decltype(value)>, std::string>) {
                    // The coordinator resolves model files outside the dataset before transfer.
                    if (k == "lpips_checkpoints" && !value.empty()) {
                        json.field(key, absolute_folder(value).u8string());
                        return;
                    }
                    if (!value.empty() && train_path_spec(choices).is_path) {
                        const auto path = fs::u8path(value);
                        const auto relative = path.is_absolute() ? path.lexically_relative(root) : path;
                        if (relative.empty() || *relative.begin() == "..")
                            throw std::runtime_error(spirula::i18n::format(msg::machine_input_path, {key}));
                        json.field(key, relative.generic_u8string());
                        return;
                    }
                }
                json.field_raw(key, json_field::emit(value));
            };
#define SS_MACHINE_SETTING(type, member, default_, section, tier, choices) \
            setting(#member, cfg.member, base.member, choices);
            SS_CONFIG_FIELDS(SS_MACHINE_SETTING)
#undef SS_MACHINE_SETTING
            json.end().end();
        }
    }
    if (dataset.empty()) throw std::runtime_error(msg::machine_checked_kind.get());
    json.end().field("dataset", dataset.u8string()).field("output", output.u8string());
    if (split_parts) json.field("split_parts", split_parts);
    if (!prepare.empty()) json.field_raw("prepare", prepare);
    return json.end().str();
}

// Only the operation owns this file. It is not placed in the dataset or the
// results, and it is removed even when preparation or local forwarding fails.
struct BatchFile {
    fs::path dir;
    ~BatchFile() {
        if (dir.empty()) return;
        std::error_code ec;
        fs::remove(dir / "JOB.json", ec);
        fs::remove(dir, ec);
    }
};

void phase_label(const std::string& phase) {
    if (phase == "completed") ui::TextColored(kOk, msg::batch_status_done);
    else if (phase == "failed") ui::TextColored(kErr, msg::batch_status_failed);
    else if (phase == "blocked") ui::TextColored(kErr, msg::machine_blocked);
    else if (phase == "active") ui::TextColored(kAccentText, msg::batch_status_running);
    else if (phase == "stopping") ui::TextColored(kWarn, msg::stopping);
    else if (phase == "stopped") ui::TextColored(kWarn, msg::batch_status_stopped);
    else if (phase == "cancelled") ui::TextDisabled(dmsg::cancelled);
    else ui::TextDisabled(msg::batch_status_pending);
}

void output_path(const std::string& path) {
    if (path.empty()) return;
    if (ui::IconButton(msg::machine_copy_path, Icon::Copy)) ImGui::SetClipboardText(path.c_str());
    ImGui::SameLine();
    const auto visible = elide_middle(path, ImGui::GetContentRegionAvail().x);
    ui::TextRaw(visible);
    if (visible != path) ui::help_on_hover_raw(path.c_str());
}

void preview_limits(const JsonValue& inventory, const std::vector<std::string>& selection) {
    bool heading = false;
    for (const auto& node : field(inventory, "nodes").arr) {
        const auto& limits = field(node, "limits");
        const auto& name = field(node, "name").str;
        if (limits.obj.empty() || (!selection.empty() &&
            std::find(selection.begin(), selection.end(), name) == selection.end())) continue;
        if (!heading) {
            ui::CardTitle(msg::machine_limits);
            heading = true;
        }
        std::string line = name;
        if (limits.has("cores")) line += "   " + ui::format(msg::machine_cores, {field(limits, "cores").as_int()});
        if (limits.has("ram_bytes")) line += "   RAM " + byte_size(field(limits, "ram_bytes").num);
        if (limits.has("disk_bytes"))
            line += "   " + std::string(msg::machine_storage.get()) + " " + byte_size(field(limits, "disk_bytes").num);
        if (limits.has("gpus")) {
            line += "   GPU ";
            const auto& gpus = field(limits, "gpus").arr;
            if (gpus.empty()) line += msg::additional_gpus_none.get();
            for (std::size_t i = 0; i < gpus.size(); ++i) {
                if (i) line += ", ";
                line += std::to_string(gpus[i].as_int());
            }
        }
        ui::TextDisabledWrappedRaw(line);
    }
}

void finish_time(const JsonValue& item, bool summary = false) {
    const auto& seconds = field(item, "finish_seconds");
    if (seconds.is_null()) return;
    const bool estimated = field(item, "estimated").b;
    ui::TextWrapped(estimated && !summary ? msg::machine_estimated : msg::machine_finish,
                    {format_duration_coarse(seconds.num)});
    if (summary && estimated) {
        if (ImGui::GetContentRegionAvail().x > px(580)) ImGui::SameLine(0, px(24));
        ui::TextWrapped(spirula::i18n::msg::cluster_cli::estimated);
    }
}

void split_warning(int64_t parts) {
    if (parts >= 2)
        ui::TextColoredWrapped(kWarn, spirula::i18n::msg::cluster_cli::split_training_warning, {parts});
}

void task_list(const JsonValue& job, bool preview) {
    output_path(field(job, "output").str);
    const auto& tasks = field(job, "tasks").arr;
    if (preview) {
        std::set<std::string_view> shown;
        for (const auto& task : tasks) {
            const auto& node = field(task, "node").str;
            if (!node.empty() && shown.insert(node).second)
                ui::TextWrapped(msg::machine_peak_disk, {node, byte_size(field(task, "node_disk_bytes").num)});
        }
    }
    int i = 0;
    for (const auto& t : tasks) {
        ImGui::PushID(i++);
        ImGui::Separator();
        const auto& capability = field(t, "capability").str;
        const auto& gpu = field(t, "gpu");
        ui::PushBold();
        ui::TextWrappedRaw(field(t, "id").str);
        ImGui::PopFont();
        if (!capability.empty()) {
            ImGui::SameLine();
            ui::TextWrappedRaw(machine_ui::capability_name(capability));
        }
        const auto& node = field(t, "node").str;
        if (!node.empty()) {
            ImGui::SameLine();
            if (ImGui::GetContentRegionAvail().x < ImGui::CalcTextSize(node.c_str()).x + px(90)) ImGui::NewLine();
            if (gpu.is_null()) ui::TextWrappedRaw(node);
            else ui::TextWrappedRaw(node + "   GPU " + std::to_string(gpu.as_int()));
        }
        ImGui::SameLine();
        if (ImGui::GetContentRegionAvail().x < px(160)) ImGui::NewLine();
        phase_label(field(t, "phase").str);
        if (preview) {
            const auto size = [&](const char* key) {
                return std::ceil(field(t, key).num / 1048576.0);
            };
            ui::TextDisabledWrapped(msg::machine_needs,
                {size("disk_bytes"), size("ram_bytes"), size("vram_bytes"), field(t, "cores").as_int()});
            if (field(t, "phase").str != "blocked") {
                ui::TextWrapped(msg::machine_transfer, {byte_size(field(t, "transfer_bytes").num)});
                if (ImGui::GetContentRegionAvail().x > px(580)) ImGui::SameLine(0, px(24));
                finish_time(t);
            }
            spirula::cluster::preview_refusals(t, [](const std::string& reason) {
                ui::TextColoredWrappedRaw(kWarn, reason);
            });
        } else {
            ui::TextDisabled(msg::machine_attempt, {field(t, "attempt").as_int()});
            if (!field(t, "seconds").is_null())
                ui::TextDisabledWrapped(msg::machine_actual,
                    {spirula::i18n::format_duration(field(t, "seconds").num),
                     byte_size(field(t, "transferred_bytes").num)});
            if (!field(t, "progress").str.empty()) ui::TextWrappedRaw(field(t, "progress").str);
            const auto& warning = field(t, "speed_warning").str;
            if (!warning.empty()) ui::TextColoredWrappedRaw(kWarn, warning);
        }
        if (const auto& detail = field(t, "detail").str; !detail.empty())
            ui::TextColoredWrappedRaw(kWarn, spirula::cluster::placement_failure(t, detail));
        output_path(field(t, "output").str);
        ImGui::PopID();
    }
}

}  // namespace

Machines::Result Machines::execute(Operation op) {
    auto& req = op.request;
    Result result;
    try {
        BatchFile file;
        if (!op.rows.empty()) op.snapshot = batch_json(op.rows, op.split_parts);
        if (!op.snapshot.empty()) {
            file.dir = spirula::reserve_file_directory(fs::u8path(app::config_dir()) / "machine-batch");
            req.job_file = file.dir / "JOB.json";
            if (!spirula::write_file_atomic(req.job_file, op.snapshot.data(), op.snapshot.size()))
                throw std::runtime_error(msg::machine_write_failed.get());
        } else if (!req.job_file.empty()) {
            req.job_file = fs::absolute(req.job_file);
        }
        result.reply = spirula::cluster::application().execute(req);
        result.snapshot = std::move(op.snapshot);
    } catch (const std::exception& e) {
        result.reply.error = e.what();
    }
    std::fill(req.code.begin(), req.code.end(), '\0');
    return result;
}

void Machines::draw_row_status(int index, const BatchRow& row) const {
    if (!row.enabled || row_job_.empty() || row_job_ != field(job_, "job").str) return;
    const auto prefix = row_prefix(static_cast<std::size_t>(index));
    const auto& tasks = field(job_, "tasks").arr;
    if (row.does(BatchStage::Dataset)) {
        // The preparation is shared between rows. Show its status once per
        // row without duplicating the task list from the job progress card.
        const JsonValue* status = nullptr;
        for (const auto& task : tasks) {
            if (field(task, "id").str.rfind("row_", 0) == 0) continue;
            if (!status || field(status ? *status : task, "phase").str == "completed") status = &task;
            const auto& phase = field(task, "phase").str;
            if (phase == "active" || phase == "failed" || phase == "blocked" || phase == "stopping") {
                status = &task;
                break;
            }
        }
        if (status) {
            ui::TextDisabled(msg::batch_stage_dataset);
            ImGui::SameLine();
            phase_label(field(*status, "phase").str);
        }
    }
    for (const auto& task : tasks) {
        const auto& id = field(task, "id").str;
        if (id.compare(0, prefix.size(), prefix) != 0) continue;
        ui::TextDisabledRaw(id);
        ImGui::SameLine();
        phase_label(field(task, "phase").str);
        ImGui::SameLine();
        ui::TextWrappedRaw(field(task, "node").str);
    }
}

void Machines::preview_dialog() {
    if (show_preview_) {
        ui::OpenPopup(msg::machine_preview_title);
        show_preview_ = false;
    }
    if (preview_.is_null()) return;
    const auto screen = ImGui::GetIO().DisplaySize;
    ImGui::SetNextWindowSize(ImVec2(std::min(px(890), screen.x * 0.94f), std::min(px(620), screen.y * 0.9f)), ImGuiCond_Appearing);
    if (!ui::BeginPopupModal(msg::machine_preview_title)) {
        preview_ = {};
        plan_ = {};
        return;
    }
    const auto& tasks = field(preview_, "tasks").arr;
    const bool blocked = tasks.empty() || std::any_of(tasks.begin(), tasks.end(), [](const JsonValue& task) {
        return field(task, "phase").str == "blocked";
    });
    split_warning(field(preview_, "split_parts").as_int());
    ImGui::BeginChild("##assignments", ImVec2(0, -ImGui::GetFrameHeightWithSpacing() - px(8)));
    ui::PushBold();
    if (blocked) ui::TextColored(kErr, msg::machine_blocked);
    else finish_time(preview_, true);
    ImGui::PopFont();
    const auto& local = field(preview_, "local_seconds");
    if (!local.is_null())
        ui::TextWrapped(msg::machine_alone, {format_duration_coarse(local.num)});
    else ui::TextDisabledWrapped(msg::machine_alone,
        {spirula::cluster::placement_failure(field(preview_, "local"), field(preview_, "local_refusal").str)});
    if (field(preview_, "slower").b) ui::TextColoredWrapped(kWarn, msg::machine_slower);
    if (!field(preview_, "gpu_model").str.empty())
        ui::TextWrappedRaw("GPU   " + field(preview_, "gpu_model").str);
    else if (plan_.request.mixed_gpus) ui::TextDisabledWrapped(msg::machine_mixed);
    if (!plan_.request.job_file.empty()) ui::TextDisabledWrappedRaw(plan_.request.job_file.u8string());
    preview_limits(inventory_, plan_.request.nodes);
    task_list(preview_, true);
    ImGui::EndChild();
    const bool back = ui::Button(msg::cancel) || ImGui::IsKeyPressed(ImGuiKey_Escape);
    ImGui::SameLine();
    ImGui::BeginDisabled(blocked || busy());
    const bool run = ui::IconTextButton(msg::machine_run, Icon::Play, ui::Tone::Primary);
    ImGui::EndDisabled();
    if (back || run) {
        if (run) {
            plan_.request.action = Action::Run;
            submit(std::move(plan_));
        }
        preview_ = {};
        plan_ = {};
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void Machines::job_progress(float width) {
    const auto& job = field(job_, "job").str;
    if (job.empty()) return;
    ui::BeginCard("##machine_progress", width);
    const auto& tasks = field(job_, "tasks").arr;
    const bool benchmark = !tasks.empty() && !field(tasks.front(), "capability").str.empty();
    ui::CardTitle(benchmark ? msg::machine_benchmarks : msg::machine_progress);
    ui::TextWrappedRaw(job);
    split_warning(field(job_, "split_parts").as_int());
    int done = 0;
    bool resume = false;
    for (const auto& task : tasks) {
        const auto& phase = field(task, "phase").str;
        if (phase == "completed") ++done;
        if (phase == "stopped" && field(task, "kind").str == "train" &&
            field(task, "attempt").as_int() < spirula::cluster::kMaxAttempts)
            resume = true;
    }
    if (!tasks.empty()) ui::ProgressBar(static_cast<float>(done) / static_cast<float>(tasks.size()),
                                      ImVec2(-1, 0), msg::machine_done, {done, tasks.size()});
    ImGui::BeginDisabled(busy());
    if (running_) {
        if (ui::IconTextButton(msg::machine_stop_job, Icon::Stop)) confirm(Action::Cancel, job);
    } else if (resume) {
        ImGui::BeginDisabled(!all_ && nodes_.empty());
        if (ui::IconTextButton(msg::resume, Icon::Resume, ui::Tone::Primary)) {
            Operation op;
            op.request.action = Action::Resume;
            op.request.job_id = job;
            op.request.nodes = nodes_;
            submit(std::move(op));
        }
        ImGui::EndDisabled();
    }
    ImGui::EndDisabled();
    task_list(job_, false);
    ui::EndCard();
}

bool Machines::draw_batch(const std::vector<BatchRow>& rows) {
    bool browse = false, split_ready = true;
    ImGui::Spacing();
    ImGui::BeginDisabled(lock_batch());
    if (ui::RadioButton(msg::machine_checked, !from_file_)) from_file_ = false;
    ImGui::SameLine();
    if (ui::RadioButton(msg::machine_job_file, from_file_)) from_file_ = true;
    if (from_file_) {
        ImGui::SetNextItemWidth(std::max(px(100), ImGui::GetContentRegionAvail().x -
                                ui::IconTextButtonWidth(dmsg::browse) - ImGui::GetStyle().ItemSpacing.x));
        ui::InputTextRaw("###machine_job_path", &job_file);
        ImGui::SameLine();
        browse = ui::IconTextButton(dmsg::browse, Icon::Folder);
    } else {
        ui::TextDisabledWrapped(msg::machine_checked_kind);
        if (std::any_of(rows.begin(), rows.end(), [](const BatchRow& row) {
                return row.enabled && row.does(BatchStage::Dataset);
            }))
            ui::TextDisabledWrapped(msg::machine_prepare_help);
        const auto& split = msg::machine_split_training;
        if (ImGui::CalcTextSize(split.get()).x + 2 * ImGui::GetFrameHeight() > ImGui::GetContentRegionAvail().x) {
            ui::detail::switch_box(ui::detail::label("", split.id), &split_training_);
            ImGui::SameLine();
            ImGui::AlignTextToFramePadding();
            ui::TextWrapped(split);
        } else ui::Checkbox(split, &split_training_);
        if (split_training_) {
            ImGui::SetNextItemWidth(px(140));
            if (ui::InputInt(msg::machine_split_parts, &split_parts_, 1))
                split_parts_ = std::clamp(split_parts_, 2, 254);
            split_warning(split_parts_);
            int runs = 0;
            for (const auto& row : rows) {
                if (!row.enabled || !row.does(BatchStage::Train)) continue;
                runs += batch_num_runs(row);
                if (!row.partition.empty() || row.partition_part != -1)
                    split_ready = false;
            }
            split_ready = split_ready && runs == 1;
            if (!split_ready) ui::TextColoredWrapped(kWarn, msg::machine_split_run);
        }
    }
    ImGui::EndDisabled();
    ImGui::BeginDisabled(busy() || running_);
    if (ui::Checkbox(msg::machine_all, &all_)) nodes_.clear();
    for (const auto& n : field(inventory_, "nodes").arr) {
        ImGui::PushID(field(n, "name").str.c_str());
        select_node(n, true);
        ImGui::PopID();
    }
    ui::Checkbox(msg::machine_mixed, &mixed_gpus_);
    ui::help_on_hover_disabled(msg::machine_mixed_help);
    const bool enabled = from_file_ ? job_file.find_first_not_of(" \t\r\n") != std::string::npos :
        std::any_of(rows.begin(), rows.end(), [](const BatchRow& r) { return r.enabled; });
    ImGui::BeginDisabled(!enabled || !split_ready || (!all_ && nodes_.empty()));
    if (ui::IconTextButton(msg::machine_preview, Icon::Machines, ui::Tone::Primary)) {
        Operation op;
        op.request.action = Action::Preview;
        op.request.nodes = nodes_;
        op.request.mixed_gpus = mixed_gpus_;
        if (from_file_) op.request.job_file = fs::u8path(job_file);
        else {
            op.rows = rows;
            if (split_training_) op.split_parts = split_parts_;
        }
        plan_.request = op.request;
        submit(std::move(op));
    }
    ImGui::EndDisabled();
    ImGui::EndDisabled();
    feedback();
    ImGui::Spacing();
    ImGui::BeginDisabled(busy());
    ImGui::SetNextItemWidth(px(260));
    ui::InputText(msg::machine_job_id, &job_lookup_);
    if (ImGui::GetContentRegionAvail().x > px(560)) ImGui::SameLine();
    if (ui::IconTextButton(msg::machine_status, Icon::Reset)) {
        Operation op;
        op.request.action = Action::Status;
        op.request.job_id = job_lookup_;
        submit(std::move(op));
    }
    ImGui::EndDisabled();
    if (!job_.is_null() && field(job_, "job").str.empty()) ui::TextDisabled(msg::machine_no_job);
    job_progress();
    preview_dialog();
    confirmation();
    return browse;
}

}  // namespace gui
