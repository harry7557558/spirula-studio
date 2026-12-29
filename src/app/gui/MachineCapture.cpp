#include "app/gui/MachineCapture.h"

#if defined(SS_TOOL_CLUSTER) && defined(SS_TOOL_SFM)
#include "app/gui/BatchProcess.h"
#include "app/gui/DatasetJobInputs.h"
#include "app/gui/SfmOptions.h"
#include "app/gui/SourceList.h"
#include "app/LidarDataset.h"
#include "cluster/Manifest.h"
#include "cluster/store/PathSafety.h"
#include "core/Ascii.h"
#include "core/AtomicFile.h"
#include "core/FileStamp.h"
#include "data/DatasetParser.h"
#include "data/ImageColors.h"
#include "sfm/core/WorkspaceLock.h"

#include <algorithm>
#include <atomic>
#include <optional>
#include <set>
#include <stdexcept>

namespace gui {
namespace {
namespace fs = std::filesystem;
using spirula::cluster::detail::plain_status;
using spirula::cluster::detail::unlinked_root;
using spirula::cluster::resolve_path;

void require(bool ok, const std::string& message) {
    if (!ok) throw std::runtime_error(message);
}

void write_json(const fs::path& path, const std::string& text) {
    require(spirula::write_file_atomic(path, text.data(), text.size()), "Cannot write " + path.string());
}

bool boolean(const JsonValue& object, const char* key) {
    const auto* v = object.find(key);
    if (!v) return false;
    require(v->type == JsonValue::Type::Bool, std::string(key) + " must be a boolean");
    return v->b;
}

std::string local_path(const JsonValue& value) {
    const auto& path = value.as_string();
    require(path.find('\0') == std::string::npos && fs::u8path(path).is_absolute(),
            "Capture paths must be absolute local paths");
    return fs::u8path(path).string();
}

bool inside(const fs::path& path, const fs::path& root) {
    const auto rel = path.lexically_relative(root);
    return !rel.empty() && *rel.begin() != "..";
}

void require_separate(const fs::path& workspace, const fs::path& source) {
    const auto path = fs::canonical(source);
    require(!inside(path, workspace) && !inside(workspace, path),
            "The private workspace overlaps an input: " + source.string());
}

void check_tree(const fs::path& root) {
    for (const auto& entry : fs::recursive_directory_iterator(root)) plain_status(entry.path());
}

// Reject options that a preset reader would otherwise sanitize away before the
// unattended run can explain why the requested reconstruction is unavailable.
void check_preset(const std::string& path) {
    PresetHeader header;
    const auto root = read_preset_file(path, PresetKind::Dataset, header);
    const auto* settings = root.find("settings");
    require(settings && settings->is_object(), "Missing dataset preset settings");
    for (const char* key : {"sfm_features", "sfm_matcher"})
        if (const auto* choice = settings->find(key))
            require(choice->type == JsonValue::Type::Number && choice->num == 0,
                    "Machines requires the built-in SIFT and brute-force matcher");
    if (const auto* args = settings->find("sfm_extra_args"))
        require(args->type == JsonValue::Type::String && args->str.empty(), "Extra SfM flags are not supported");
    if (const auto* options = settings->find("sfm_options")) {
        require(options->is_object(), "Invalid SfM options");
        SfmOptionMap supplied;
        for (const auto& [flag, v] : options->obj) {
            require(v.type == JsonValue::Type::String, "Invalid SfM option: " + flag);
            supplied.emplace(flag, v.str);
        }
        sanitize_sfm_options(supplied);
        require(supplied.size() == options->obj.size(), "Invalid or unsupported SfM option");
    }
}

void check_solve(const DatasetSettings& settings) {
    const SfmJob& job = settings.sfm;
    require(!settings.colmap_engine && job.features == 0 && job.matcher == 0,
            "Machines requires the built-in SIFT and brute-force matcher");
    for (const auto& [flag, value] : active_sfm_options(job))
        require(flag == "max-features", "Unsupported native SfM option: " + flag);
    const SfmReconSettings defaults;
    require(job.extra_args.empty() && job.quality == defaults.quality && !job.mapper && !job.ba_cpu &&
            !job.distortion_refine && !job.final_per_image_intrinsics && !job.final_free_rig &&
            job.metric_gps == defaults.metric_gps && job.sensor_gauge == defaults.sensor_gauge &&
            job.exif_attitude == defaults.exif_attitude && (!job.prep.track_camera || job.track_use == defaults.track_use) &&
            (!sequential_pairing(job) || (job.overlap == defaults.overlap && job.loop_closure == defaults.loop_closure)) &&
            job.image_exposure.empty() && !job.dense.enable,
            "The selected reconstruction settings cannot be represented by a Machines solve");
}

void configure_inputs(DatasetSettings& settings) {
    SfmJob& job = settings.sfm;
    PrepJob& prep = job.prep;
    prep.photo_import = PhotoImport::Copy;
    prep.allow_hard_links = false;
    prep.review_frames = false;
    prep.flip_found_masks = settings.use_found_masks && prep.flip_found_masks;
    prep.image_gamut = job.image_gamut;
    prep.image_is_linear = job.image_is_linear;
    prep.lens_model = job.camera_model;
    if (prep.track_camera || std::any_of(prep.inputs.begin(), prep.inputs.end(),
                                         [](const PrepInput& in) { return in.is_bag; })) {
        const auto rows = lens_rows(prep, job.camera_model);
        const LensFrameSize size = [&](const LensRow& row, int& w, int& h) {
            const auto& in = prep.inputs[row.input];
            if (row.sub < 0) return source_pixel_size(in, prep.ffmpeg_exe, w, h);
            return DatasetPrep::first_image_dims((fs::path(in.path) / in.subcameras[row.sub].rel).string(), w, h);
        };
        apply_track_lenses(prep, rows, resolve_lens_rows(rows, prep.inputs, first_lens_prior(job),
                                                        factory_lookup_now(), size));
    }
    if (prep.mask_enable) {
        const auto model = cached_mask_model(settings.mask_model_id, settings.mask_detector_id);
        apply_mask_settings(prep, settings.mask, model);
        if (model.empty() && (!prep.mask_feature_prompt.empty() ||
                std::any_of(prep.inputs.begin(), prep.inputs.end(), [](const PrepInput& in) { return in.mask_dir.empty(); })))
            throw std::runtime_error("Mask model is not cached: " + settings.mask_model_id);
    }
}

// Track files and telemetry are part of the solve, not references back into
// the coordinator. Bag logs already live below sensors/; keep their native names.
void stage_sensors(const SfmJob& job, sfm::Manifest& manifest) {
    const fs::path ws(job.prep.workspace);
    std::map<fs::path, std::string> staged;
    auto stage = [&](std::string& value) {
        if (value.empty()) return;
        const fs::path from = (ws / fs::u8path(value)).lexically_normal();
        require(fs::is_regular_file(plain_status(from)), "Missing capture sensor file: " + from.string());
        if (inside(from, ws / "sensors")) {
            value = from.lexically_relative(ws).generic_u8string();
            resolve_path(ws, value);
            return;
        }
        if (!inside(from, ws / "tracks")) {
            // A dropped dataset can describe a video outside its images. Never
            // let a path in its record authorize the upload of another file.
            require(std::any_of(job.prep.inputs.begin(), job.prep.inputs.end(), [&](const PrepInput& in) {
                return in.is_video && !in.is_bag && fs::equivalent(from, in.path);
            }), "Capture telemetry is not a selected source: " + from.string());
        }
        auto [it, added] = staged.try_emplace(from);
        if (added) {
            it->second = "sensors/" + std::to_string(staged.size()) + from.extension().u8string();
            const auto to = resolve_path(ws, it->second);
            fs::create_directories(to.parent_path());
            const auto stamp = spirula::size_time_stamp(from);
            require(!stamp.empty(), "Cannot identify capture sensor file");
            if (spirula::size_time_stamp(to) != stamp) {
                fs::copy_file(from, to, fs::copy_options::overwrite_existing);
                require(spirula::size_time_stamp(from) == stamp, "Capture sensor changed during preparation");
                fs::last_write_time(to, fs::last_write_time(from));
            }
        }
        value = it->second;
    };
    for (auto& capture : manifest.captures) {
        stage(capture.track);
        stage(capture.telemetry);
    }
}

void save_capture(const SfmJob& job, const PrepResult& prep, const LidarPrep& lidar,
                  sfm::Manifest manifest) {
    const fs::path ws(job.prep.workspace);
    require(prep.image_dir == (ws / "images").string() && !prep.mask_dir_flipped &&
            (prep.mask_dir.empty() || prep.mask_dir == (ws / "masks").string()),
            "Native capture did not produce private images and normalized masks");
    require(job.mask_features || !prep.masks_segment, "Segment-only feature masks are not supported");
    manifest.image_dir.clear();
    manifest.mask_dir.clear();
    manifest.camera_mode = sfm_pick(kSfmCameraMode, job.camera_mode);
    manifest.image_gamut = job.image_gamut;
    if (job.image_is_linear) manifest.image_linear = *job.image_is_linear ? 1 : 0;
    if (!job.image_gamut.empty() || job.image_is_linear)
        manifest.image_colors.try_emplace(".", spirula::ImageColor{job.image_gamut, job.image_is_linear});
    if (!lidar.sfm_args.empty()) {
        // render_scan_views emits one named model and focal, in this order.
        const auto& args = lidar.sfm_args;
        require(args.size() == 4 && args[0] == "--camera-model" && args[2] == "--focal",
                "Unsupported scan camera options");
        const auto eq = args[1].find('=');
        require(eq != std::string::npos && eq > 0 && args[3].substr(0, eq + 1) == args[1].substr(0, eq + 1),
                "Inconsistent scan camera overrides");
        sfm::ManifestCamera camera;
        camera.prefix = args[1].substr(0, eq);
        camera.model = args[1].substr(eq + 1);
        camera.focal = std::stod(args[3].substr(eq + 1));
        manifest.cameras.push_back(std::move(camera));
    }
    // Every embedded folder is interpreted beneath the worker's image root.
    const auto folder = [&](const std::string& name) {
        if (!name.empty() && name != ".") resolve_path(ws / "images", name);
    };
    for (const auto& c : manifest.cameras) folder(c.prefix);
    for (const auto& c : manifest.captures) folder(c.prefix);
    for (const auto& x : manifest.exif) folder(x.prefix);
    for (const auto& rig : manifest.rigs) {
        folder(rig.name);
        for (const auto& name : rig.captures) folder(name);
        for (const auto& member : rig.members) folder(member.prefix);
    }
    for (const auto& sequence : manifest.sequences)
        for (const auto& name : sequence.members) folder(name);
    for (const auto& in : job.prep.inputs) {
        if (!in.is_bag) continue;
        for (const auto& name : bag_folders(in)) {
            const auto prefix = in.subdir.empty() ? name : in.subdir + "/" + name;
            require(std::any_of(manifest.captures.begin(), manifest.captures.end(),
                                [&](const auto& c) { return c.prefix == prefix && !c.telemetry.empty(); }),
                    "Missing native bag sensor log for " + prefix);
        }
    }
    stage_sensors(job, manifest);
    write_json(ws / "capture.json", sfm::manifest_write(manifest, true));

    const auto& scans = job.lidar;
    if (scans.enabled()) {
        JsonWriter align;
        align.object().field("in_frame", scans.in_frame).field("bag_settings", scans.bag_settings)
             .field("masks", !prep.mask_dir.empty()).key("clouds").array();
        for (const auto& path : scans.clouds) {
            const auto stamp = spirula::size_time_stamp(path);
            require(!stamp.empty(), "Cannot identify scan: " + path);
            align.object().field("path", fs::path(path).u8string()).field("stamp", stamp)
                 .field("anchors", spirula::size_time_stamp(app::lidar::cloud_anchors_path(path))).end();
        }
        write_json(ws / "align.json", align.end().end().str());
    } else {
        fs::remove(ws / "align.json");
    }
    JsonWriter selection;
    selection.object().field("mask_features", job.mask_features)
        .field("max_features", std::stoi(sfm_option_value(job, sfm_feature_count_flag(job.features))))
        .field("pairs", job.pairs == kPairsPrefilter ? "auto" : sfm_pick(kSfmPairs, job.pairs))
        .field("camera_model", job.camera_model).field("focal", job.init_focal_px)
        .field_raw("image_colors", spirula::write_image_colors(manifest.image_colors)).end();
    write_json(ws / "selection.json", selection.str());
}

}  // namespace

void prepare_machine_capture(const fs::path& request, const fs::path& workspace) {
    const auto input = json_parse_file(request.string());
    const auto* sources = input.find("sources");
    require(sources && sources->is_array() && !sources->arr.empty(), "Expected capture sources");
    std::set<std::string> keys;
    for (const auto& [key, value] : input.obj)
        require(keys.insert(key).second && (key == "sources" || key == "preset" || key == "workspace" ||
                key == "rebuild" || key == "scans" || key == "in_frame" || key == "topics"),
                "Unexpected or duplicate capture field: " + key);
    const bool rebuild = boolean(input, "rebuild");
    require(!workspace.empty(), "Missing private capture workspace");
    const fs::path ws = fs::weakly_canonical(fs::absolute(workspace));
    if (fs::exists(workspace)) {
        unlinked_root(workspace);
        check_tree(ws);
    }
    std::optional<spirula::FileLock> source_lock;
    fs::path source_workspace;
    if (const auto* original = input.find("workspace")) {
        source_workspace = unlinked_root(local_path(*original));
        require_separate(ws, source_workspace);
        const auto lock = source_workspace / sfm::resume::kDir / sfm::resume::kRunLock;
        if (fs::is_directory(plain_status(lock.parent_path())) && fs::is_regular_file(plain_status(lock)))
            source_lock.emplace(lock, spirula::FileLock::no_handle, spirula::FileLock::Mode::ExistingReadOnly);
    }
    BatchRow row;
    row.dataset = ws.string();
    for (const auto& source : sources->arr) {
        const std::string path = local_path(source);
        require_separate(ws, path);
        const auto status = plain_status(path);
        require(fs::is_directory(status) || (fs::is_regular_file(status) && (is_video_path(path) || is_bag_path(path))),
                "Expected a photo folder, video or bag: " + path);
        row.sources.push_back(path);
    }
    if (const auto* preset = input.find("preset")) {
        if (is_dataset_preset_name(preset->as_string())) row.dataset_preset.name = preset->str;
        else {
            row.dataset_preset.path = local_path(*preset);
            check_preset(row.dataset_preset.path);
        }
    }
    BagTopics topics;
    if (const auto* selected = input.find("topics")) {
        require(selected->is_object(), "Expected bag topics by source");
        for (const auto& [key, list] : selected->obj) {
            const auto path = fs::u8path(key).string();
            require(list.is_array() && std::find(row.sources.begin(), row.sources.end(), path) != row.sources.end() &&
                    topics.try_emplace(path).second, "Invalid bag topic selection: " + key);
            for (const auto& topic : list.arr) {
                require(!topic.as_string().empty(), "Expected a bag topic name");
                topics.at(path).push_back(topic.str);
            }
        }
    }

    DatasetSettings settings;
    std::vector<PrepInput> inputs;
    std::string output, error;
    if (!batch_build_dataset_job(row, "ffmpeg", inputs, settings, output, error, {}, topics))
        throw std::runtime_error(error);
    check_solve(settings);
    for (const auto& in : inputs) {
        if (!in.is_video) {
            require_separate(ws, in.path);
            check_tree(unlinked_root(in.path));
        }
        if (!in.mask_dir.empty()) {
            require_separate(ws, in.mask_dir);
            check_tree(unlinked_root(in.mask_dir));
        }
        if (in.is_bag) require(in.bag_scan && !bag_folders(in).empty(), "No usable camera topics in " + in.path);
    }
    SfmJob& job = settings.sfm;
    PrepJob& prep = job.prep;
    prep.inputs = std::move(inputs);
    prep.workspace = output;
    configure_inputs(settings);
    job.lidar.in_frame = boolean(input, "in_frame");
    if (const auto* scans = input.find("scans")) {
        require(scans->is_array(), "Expected a list of scans");
        for (const auto& scan : scans->arr) {
            const auto path = local_path(scan);
            const auto ext = spirula::ascii_lower(fs::path(path).extension().string());
            require((ext == ".e57" || ext == ".las" || ext == ".ply") && fs::is_regular_file(plain_status(path)),
                    "Expected an E57, LAS or PLY scan: " + path);
            require_separate(ws, path);
            job.lidar.clouds.push_back(path);
        }
    }

    if (!source_workspace.empty()) {
        SfmJob check = job;
        check.prep.workspace = source_workspace.string();
        add_bag_clouds(check.prep, check.lidar);
        if (!snapshot_frame_sources(check.prep, error)) throw std::runtime_error(error);
        const auto prior = probe_workspace(check.prep.workspace, check.prep.inputs);
        const auto record = read_plan_record(check.prep.workspace, check.prep);
        const auto plan = plan_dataset(plan_job(check), prior, record, check.request);
        if (!rebuild) SfmRunner::require_capture_plan(prior, plan);
    }
    job.request.redo_frames = job.request.redo_masks = rebuild;
    if (rebuild) prep.resume = true;
    RecordedScans scans;
    scans.in_frame = job.lidar.in_frame;
    for (const auto& path : job.lidar.clouds) {
        RecordedScan scan;
        scan.path = path;
        scans.rows.push_back(std::move(scan));
    }
    add_bag_clouds(prep, job.lidar);
    MaskRecordDraft draft{dataset_settings_json(settings),
                          encode_record_inputs({prep.inputs, prep.mask_clicks, &scans}, output)};
    SfmRunner runner;
    runner.update(job);
    runner.run(std::move(job), std::move(draft), [&](const SfmJob& prepared, const PrepResult& frames, const LidarPrep& lidar) {
        save_capture(prepared, frames, lidar, runner.build_manifest(prepared, frames));
    });
    if (runner.state() != SfmRunner::State::Done) throw std::runtime_error(runner.error());
}

void align_machine_capture(const fs::path& workspace, const fs::path& dataset) {
    const auto ws = unlinked_root(workspace);
    const auto root = unlinked_root(dataset);
    require_separate(ws, root);
    const sfm::resume::WorkspaceLock snapshot(ws.string());
    const auto saved = json_parse_file(resolve_path(ws, "align.json").string());
    const auto* clouds = saved.find("clouds");
    require(clouds && clouds->is_array() && !clouds->arr.empty(), "Missing native scan selection");
    LidarJob job;
    job.in_frame = boolean(saved, "in_frame");
    if (const auto* settings = saved.find("bag_settings")) job.bag_settings = settings->as_string();
    for (const auto& cloud : clouds->arr) {
        require(cloud.has("path") && cloud.has("stamp") && cloud.has("anchors"), "Invalid native scan record");
        const auto path = local_path(*cloud.find("path"));
        require(fs::is_regular_file(plain_status(path)) && spirula::size_time_stamp(path) == cloud.find("stamp")->as_string() &&
                spirula::size_time_stamp(app::lidar::cloud_anchors_path(path)) == cloud.find("anchors")->as_string(),
                "Scan or anchors changed after preparation: " + path);
        job.clouds.push_back(path);
    }
    check_tree(root);
    const auto images = root / "images";
    const auto sparse = root / "sparse";
    require(fs::is_directory(images) && fs::is_directory(sparse / "0") &&
            !fs::exists(sparse / "0" / app::lidar::kAlignedMarker), "Expected a freshly solved private dataset");
    for (const auto* name : {"lidar", "depths", "normals", "sparse_unaligned", "sparse.lidar_tmp"})
        require(!fs::exists(root / name), "Alignment output already exists: " + std::string(name));
    if (boolean(saved, "masks")) {
        require(fs::is_directory(root / "masks"), "Missing prepared masks in alignment dataset");
        job.mask_dir = (root / "masks").string();
    }
    const sfm::resume::WorkspaceLock target(root.string());
    for (const auto& model : fs::directory_iterator(sparse)) {
        require(model.is_directory(), "Expected numbered sparse models");
        for (const auto& [id, image] : read_images_binary(model.path().string()))
            require(fs::is_regular_file(resolve_path(images, image.name)), "Missing solved image: " + image.name);
    }
    // Scanner photographs can enter even when they were not registered in
    // the sparse model. Their relative names also become map output paths.
    const auto check_anchors = [&](const fs::path& file) {
        if (!fs::exists(plain_status(file))) return;
        for (const auto& anchor : app::lidar::read_anchors(file.string()))
            resolve_path(images, anchor.name);
    };
    for (const auto& path : job.clouds) check_anchors(app::lidar::cloud_anchors_path(path));
    const auto anchors = resolve_path(ws, "lidar/anchors.json");
    if (fs::exists(anchors)) {
        check_anchors(anchors);
        fs::create_directory(root / "lidar");
        fs::copy_file(anchors, root / "lidar" / "anchors.json");
    }
    RunProgress progress;
    std::atomic<bool> cancel{false};
    std::string error;
    if (!run_lidar_step(job, root.string(), images.string(), progress, nullptr, nullptr, cancel, error))
        throw std::runtime_error(error);
}

}  // namespace gui
#endif
