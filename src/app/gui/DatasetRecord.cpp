#include "app/gui/DatasetRecord.h"

#include "core/AtomicFile.h"
#include "core/RelativePath.h"
#include "data/JsonWrite.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <limits>
#include <mutex>
#include <random>

namespace fs = std::filesystem;

namespace gui {

namespace {

const char* const kStepNames[kNumSteps] = {"frames", "masks", "model", "dense", "geometry"};

std::mutex& record_mutex() {
    static std::mutex mu;
    return mu;
}

JsonValue read_root(const std::string& workspace) {
    std::error_code ec;
    const fs::path file = fs::path(workspace) / kDatasetRecordFile;
    if (workspace.empty() || !fs::is_regular_file(file, ec)) return {};
    try {
        JsonValue v = json_parse_file(file.string());
        if (v.is_object()) return v;
    } catch (const std::exception&) {
    }
    return {};
}

// Atomic, so a run killed mid-write leaves the old record.
void write_root(const std::string& workspace, const JsonValue& root) {
    const fs::path file = fs::path(workspace) / kDatasetRecordFile;
    JsonWriter w;
    json_write(w, root);
    const std::string text = w.str();
    try {
        spirula::write_file_atomic(spirula::resolve_output_symlink(file), text.data(), text.size());
    } catch (const std::exception&) {
    }
}

JsonValue str(const std::string& s) {
    JsonValue v;
    v.type = JsonValue::Type::String;
    v.str = s;
    return v;
}

JsonValue num(double d) {
    JsonValue v;
    v.type = JsonValue::Type::Number;
    v.num = d;
    return v;
}

JsonValue boolean(bool b) {
    JsonValue v;
    v.type = JsonValue::Type::Bool;
    v.b = b;
    return v;
}

JsonValue array() {
    JsonValue v;
    v.type = JsonValue::Type::Array;
    return v;
}

JsonValue object() {
    JsonValue v;
    v.type = JsonValue::Type::Object;
    return v;
}

JsonValue object_at(const JsonValue& root, const char* key) {
    const JsonValue* value = root.find(key);
    return value && value->is_object() ? *value : object();
}

void set(JsonValue& obj, const std::string& key, JsonValue v) {
    for (auto& [k, old] : obj.obj)
        if (k == key) {
            old = std::move(v);
            return;
        }
    obj.obj.emplace_back(key, std::move(v));
}

std::string text(const JsonValue& obj, const char* key) {
    const JsonValue* v = obj.find(key);
    return v ? v->as_string() : std::string();
}

// The step a key of DatasetPreset.cpp's field table feeds, by its spelling.
Step settings_step(const std::string& key) {
    auto starts = [&](const char* p) { return key.rfind(p, 0) == 0; };
    if (starts("mask_") || key == "use_found_masks" || key == "flip_found_masks")
        return Step::Masks;
    if (starts("geometry_")) return Step::Geometry;
    if (starts("dense_")) return Step::Dense;
    if (starts("sfm_") || starts("colmap_") || starts("image_") || key == "engine_colmap" ||
        starts("point_color_"))
        return Step::Model;
    return Step::Frames;
}

StepRecord decode_step(const JsonValue& v) {
    StepRecord r;
    if (!v.is_object()) return r;
    r.present = true;
    r.id = text(v, "id");
    r.frames_id = text(v, "frames_id");
    r.masks_id = text(v, "masks_id");
    r.model_id = text(v, "model_id");
    r.complete = v.find("complete") && v.find("complete")->as_bool();
    if (const JsonValue* f = v.find("fields"); f && f->is_array())
        for (const JsonValue& e : f->arr)
            if (e.is_array() && e.arr.size() == 3)
                r.fields.push_back(
                    {e.arr[0].as_string(), e.arr[1].as_string(), e.arr[2].as_string()});
    if (const JsonValue* m = v.find("made"); m && m->is_array())
        for (const JsonValue& e : m->arr) r.made.push_back(e.as_string());
    r.replaces = v.find("replaces") && v.find("replaces")->as_bool();
    if (const JsonValue* cs = v.find("captures"); cs && cs->is_array())
        for (const JsonValue& c : cs->arr) {
            PrepCapture pc;
            pc.subdir = text(c, "subdir");
            pc.path = text(c, "path");
            pc.fps = c.get_double("fps", 0.0);
            pc.time_offset = c.get_double("time_offset", 0.0);
            pc.lidar_file = text(c, "lidar_file");
            pc.lidar_stamp = text(c, "lidar_stamp");
            pc.lockstep = c.find("lockstep") && c.find("lockstep")->as_bool();
            if (!pc.path.empty()) r.captures.push_back(std::move(pc));
        }
    return r;
}

JsonValue encode_step(const StepRecord& r) {
    JsonValue v = object();
    set(v, "id", str(r.id));
    if (!r.frames_id.empty()) set(v, "frames_id", str(r.frames_id));
    if (!r.masks_id.empty()) set(v, "masks_id", str(r.masks_id));
    if (!r.model_id.empty()) set(v, "model_id", str(r.model_id));
    set(v, "complete", boolean(r.complete));
    JsonValue fields = array();
    for (const StepField& f : r.fields) {
        JsonValue e = array();
        e.arr = {str(f.key), str(f.scope), str(f.value)};
        fields.arr.push_back(std::move(e));
    }
    set(v, "fields", std::move(fields));
    if (!r.made.empty()) {
        JsonValue made = array();
        for (const std::string& m : r.made) made.arr.push_back(str(m));
        set(v, "made", std::move(made));
    }
    if (r.replaces) set(v, "replaces", boolean(true));
    if (!r.captures.empty()) {
        JsonValue captures = array();
        for (const PrepCapture& pc : r.captures) {
            JsonValue c = object();
            set(c, "subdir", str(pc.subdir));
            set(c, "path", str(pc.path));
            set(c, "fps", num(pc.fps));
            if (pc.time_offset != 0.0) set(c, "time_offset", num(pc.time_offset));
            if (!pc.lidar_file.empty()) {
                set(c, "lidar_file", str(pc.lidar_file));
                set(c, "lidar_stamp", str(pc.lidar_stamp));
            }
            set(c, "lockstep", boolean(pc.lockstep));
            captures.arr.push_back(std::move(c));
        }
        set(v, "captures", std::move(captures));
    }
    return v;
}

}  // namespace

DatasetRecord read_dataset_record(const std::string& workspace) {
    DatasetRecord rec;
    const JsonValue root = read_root(workspace);
    if (!root.is_object()) return rec;
    rec.present = true;
    if (const JsonValue* s = root.find("settings")) rec.settings = *s;
    if (const JsonValue* i = root.find("inputs")) rec.inputs = *i;
    if (const JsonValue* steps = root.find("steps"))
        for (int k = 0; k < kNumSteps; k++)
            if (const JsonValue* s = steps->find(kStepNames[k]))
                rec.steps[k] = decode_step(*s);
    if (const JsonValue* f = root.find("folders"); f && f->is_object()) {
        rec.folders.image_dir = text(*f, "image_dir");
        rec.folders.mask_dir = text(*f, "mask_dir");
        rec.folders.mask_flipped =
            f->find("mask_flipped") && f->find("mask_flipped")->as_bool();
    }
    const JsonValue* by_step = root.find("step_settings");
    const JsonValue* inputs_by_step = root.find("step_inputs");
    for (int k = 0; k < kNumSteps; k++)
        if (const JsonValue* i = inputs_by_step ? inputs_by_step->find(kStepNames[k]) : nullptr)
            rec.step_inputs[k] = *i;
    if (by_step && rec.settings.is_object())
        for (auto& [key, value] : rec.settings.obj) {
            const JsonValue* made = by_step->find(kStepNames[(int)settings_step(key)]);
            if (const JsonValue* v = made ? made->find(key) : nullptr) value = *v;
        }
    return rec;
}

void write_record_settings(const std::string& workspace,
                           const std::string& settings_json,
                           const std::string& inputs_json,
                           const bool makes[kNumSteps],
                           RecordSettingsSource source) {
    if (workspace.empty()) return;
    std::lock_guard<std::mutex> lk(record_mutex());
    JsonValue root = read_root(workspace);
    if (!root.is_object()) root = object();
    set(root, "version", num(1));
    JsonValue settings, inputs;
    try {
        settings = json_parse(settings_json);
        inputs = json_parse(inputs_json);
    } catch (const std::exception&) {
        return;
    }
    const int masks = (int)Step::Masks;
    const JsonValue* steps = root.find("steps");
    const JsonValue* mask_step = steps ? steps->find(kStepNames[masks]) : nullptr;
    const JsonValue* complete = mask_step ? mask_step->find("complete") : nullptr;
    const JsonValue* marker = root.find("masks_snapshot_by_step");
    const bool have_completed_masks = complete && complete->as_bool();
    const bool launch = source == RecordSettingsSource::Launch;
    const bool upgrade_masks = launch && !(marker && marker->as_bool());
    for (const char* slot : {"step_settings", "step_inputs"}) {
        JsonValue by_step = object_at(root, slot);
        const bool input_slot = std::string(slot) == "step_inputs";
        if (upgrade_masks && !have_completed_masks) {
            // Older versions could write this snapshot before making masks.
            auto& entries = by_step.obj;
            entries.erase(std::remove_if(entries.begin(), entries.end(), [&](const auto& e) {
                return e.first == kStepNames[masks];
            }), entries.end());
        } else if (!launch || upgrade_masks) {
            // Keep the Masks fallback before updating the top-level values.
            const JsonValue* snapshot = by_step.find(kStepNames[masks]);
            if (!snapshot || !snapshot->is_object())
                if (const JsonValue* old = root.find(input_slot ? "inputs" : "settings");
                    old && old->is_object())
                    set(by_step, kStepNames[masks], *old);
        }
        for (int k = 0; k < kNumSteps; k++)
            if (k != masks && makes[k])
                set(by_step, kStepNames[k], input_slot ? inputs : settings);
        set(root, slot, std::move(by_step));
    }
    if (upgrade_masks && have_completed_masks)
        set(root, "masks_snapshot_by_step", boolean(true));
    set(root, "settings", std::move(settings));
    set(root, "inputs", std::move(inputs));
    write_root(workspace, root);
}

std::string new_step_id() {
    static std::mutex mu;
    static std::mt19937_64 rng(std::random_device{}() ^
                               (uint64_t)std::chrono::steady_clock::now()
                                   .time_since_epoch()
                                   .count());
    std::lock_guard<std::mutex> lk(mu);
    char buf[24];
    std::snprintf(buf, sizeof buf, "%016llx", (unsigned long long)rng());
    return buf;
}

void write_step_record(const std::string& workspace, Step step,
                       const StepRecord& rec, JsonValue mask_inputs,
                       const std::string& mask_settings_json) {
    if (workspace.empty()) return;
    std::lock_guard<std::mutex> lk(record_mutex());
    JsonValue root = read_root(workspace);
    if (!root.is_object()) root = object();
    set(root, "version", num(1));
    JsonValue steps = object_at(root, "steps");
    set(steps, kStepNames[(int)step], encode_step(rec));
    set(root, "steps", std::move(steps));
    if (step == Step::Masks && mask_inputs.is_object()) {
        set(root, "masks_snapshot_by_step", boolean(true));
        JsonValue inputs = object_at(root, "step_inputs");
        set(inputs, "masks", std::move(mask_inputs));
        set(root, "step_inputs", std::move(inputs));
        if (!mask_settings_json.empty()) {
            JsonValue settings = object_at(root, "step_settings");
            set(settings, "masks", json_parse(mask_settings_json));
            set(root, "step_settings", std::move(settings));
        }
    }
    write_root(workspace, root);
}

void write_record_folders(const std::string& workspace,
                          const RecordFolders& folders) {
    if (workspace.empty()) return;
    auto encode = [&](const std::string& dir) {
        if (dir.empty()) return std::string();
        std::error_code ec;
        fs::path p = fs::u8path(dir);
        if (!p.is_absolute() && !p.has_root_name() && !p.has_root_directory())
            p = fs::absolute(fs::u8path(workspace), ec) / p;
        return spirula::relative_to_dir(p.u8string(), workspace);
    };
    std::lock_guard<std::mutex> lk(record_mutex());
    JsonValue root = read_root(workspace);
    if (!root.is_object()) root = object();
    set(root, "version", num(1));
    JsonValue f = object();
    if (!folders.image_dir.empty()) set(f, "image_dir", str(encode(folders.image_dir)));
    if (!folders.mask_dir.empty()) set(f, "mask_dir", str(encode(folders.mask_dir)));
    if (folders.mask_flipped) set(f, "mask_flipped", boolean(true));
    set(root, "folders", std::move(f));
    write_root(workspace, root);
}

RecordFolders resolve_record_folders(const DatasetRecord& rec,
                                     const std::string& workspace) {
    auto resolve_folder = [&](const std::string& stored) -> std::string {
        if (stored.empty()) return {};
        const fs::path norm = fs::u8path(stored).lexically_normal();
        const bool anchored =
            norm.is_absolute() || norm.has_root_name() || norm.has_root_directory();
        // Keep workspace-local folders relative so TrainConfig defaults stay matched.
        if (!anchored && (norm.empty() || *norm.begin() != "..")) {
            std::string s = norm.generic_u8string();
            while (s.size() > 1 && s.back() == '/') s.pop_back();
            return s;
        }
        return spirula::resolve_from_dir(stored, workspace,
                                         /*fallback_sibling_filename=*/true);
    };
    RecordFolders out;
    if (!rec.folders.image_dir.empty() || !rec.folders.mask_dir.empty() ||
        rec.folders.mask_flipped) {
        out.image_dir = resolve_folder(rec.folders.image_dir);
        out.mask_dir = resolve_folder(rec.folders.mask_dir);
        out.mask_flipped = rec.folders.mask_flipped;
        return out;
    }
    for (const StepField& f : rec.step(Step::Model).fields) {
        if (f.key == "image_dir" && !f.value.empty() && f.value != "images") {
            out.image_dir = resolve_folder(f.value);
            break;
        }
    }
    if (out.image_dir.empty() && rec.settings.is_object()) {
        if (const JsonValue* pi = rec.settings.find("photo_import");
            pi && (int)pi->as_int(-1) == (int)PhotoImport::InPlace) {
            const RecordInputs in = decode_record_inputs(rec.inputs, workspace);
            if (in.rows.size() == 1 && !in.rows[0].is_video && !in.rows[0].path.empty())
                out.image_dir = resolve_folder(in.rows[0].path);
        }
    }
    return out;
}

namespace {

void write_lens_prior(JsonWriter& w, const LensPrior& p) {
    w.object();
    if (!p.focal.empty()) w.field("focal", p.focal);
    if (!p.distortion.empty()) w.field("distortion", p.distortion);
    if (!p.centre.empty()) w.field("centre", p.centre);
    if (p.exact >= 0) w.field("exact", p.exact != 0);
    if (p.factory == 0) w.field("factory", false);
    w.end();
}

LensPrior read_lens_prior(const JsonValue& v) {
    LensPrior p;
    p.focal = text(v, "focal");
    p.distortion = text(v, "distortion");
    p.centre = text(v, "centre");
    if (const JsonValue* e = v.find("exact"); e && e->type == JsonValue::Type::Bool)
        p.exact = e->b ? 1 : 0;
    if (const JsonValue* e = v.find("factory"); e && e->type == JsonValue::Type::Bool && !e->b)
        p.factory = 0;
    return p;
}

void write_camera_stencil(JsonWriter& w, const app::CameraStencil& s) {
    if (s.detect_border) w.field("detect_border", true);
    if (s.shrink != app::CameraStencil{}.shrink) w.field("shrink", s.shrink);
    if (!s.mask.shapes.empty())
        w.field("shapes", app::format_mask_shapes(s.mask.shapes, /*exact=*/true));
    if (!s.mask.image.empty()) w.field("image", s.mask.image);
}

void write_stencil(JsonWriter& w, const app::FrameStencil& s) {
    w.object();
    write_camera_stencil(w, s);
    if (s.per_camera()) {
        w.key("cameras").object();
        for (const auto& [camera, stencil] : s.cameras) {
            w.key(camera.c_str()).object();
            write_camera_stencil(w, stencil);
            w.end();
        }
        w.end();
    }
    w.end();
}

app::CameraStencil read_camera_stencil(const JsonValue& v) {
    app::CameraStencil s;
    s.detect_border = v.find("detect_border") && v.find("detect_border")->as_bool();
    s.shrink = (float)v.get_double("shrink", s.shrink);
    s.mask.image = text(v, "image");
    std::string error;
    if (const JsonValue* shapes = v.find("shapes");
        shapes && !app::parse_mask_shapes(shapes->as_string(), s.mask.shapes, error))
        s.mask.shapes.clear();
    return s;
}

app::FrameStencil read_stencil(const JsonValue& v) {
    app::FrameStencil s;
    static_cast<app::CameraStencil&>(s) = read_camera_stencil(v);
    if (const JsonValue* cams = v.find("cameras"); cams && cams->is_object())
        for (const auto& [camera, stencil] : cams->obj)
            if (stencil.is_object()) s.cameras[camera] = read_camera_stencil(stencil);
    return s;
}

void write_clicks(JsonWriter& w, const std::vector<MaskClick>& clicks,
                  const std::string& workspace) {
    w.array();
    for (const MaskClick& c : clicks) {
        w.object();
        w.field("x", c.x);
        w.field("y", c.y);
        w.field("positive", c.positive);
        w.field("object", c.object);
        w.field("frame", (long long)c.frame);
        w.field("position", c.position);
        w.field("source", spirula::relative_to_dir(c.source, workspace));
        w.field("camera", c.camera);
        w.end();
    }
    w.end();
}

}  // namespace

std::string encode_record_inputs(RecordInputView in, const std::string& workspace) {
    JsonWriter w;
    w.object();
    w.key("rows").array();
    for (const PrepInput& s : in.rows) {
        if (!s.scan.empty()) continue;
        w.object();
        w.field("path", spirula::relative_to_dir(s.path, workspace));
        w.field("is_video", s.is_video);
        if (s.is_bag) {
            w.key("bag").object();
            w.key("topics").array();
            for (const std::string& t : s.bag.topics) w.value(t);
            w.end();
            w.field("imu", s.bag.imu).field("gps", s.bag.gps);
            w.field("lidar", s.bag.lidar).field("lidar_imu", s.bag.lidar_imu);
            w.field("calibration", s.bag.calibration).field("rig", s.bag.rig);
            if (!s.bag.models.empty()) {
                w.key("models").object();
                for (const auto& [folder, model] : s.bag.models) w.field(folder.c_str(), model);
                w.end();
            }
            w.end();
        }
        w.field("subdir", s.subdir);
        w.field("fps", s.fps);
        if (s.is_video) w.field("motion", s.motion);
        if (s.track != 0) w.field("track", s.track);
        if (s.track_overlap > 0.0f) w.field("track_overlap", s.track_overlap);
        if (s.clipped()) {
            w.field("clip_start", s.clip_start);
            w.field("clip_end", s.clip_end);
        }
        if (s.active_lens >= 0) w.field("active_lens", s.active_lens);
        // Only a 360 row's own choice; following is what a record from before says.
        if (!s.pano_follows && s.pano_mode != app::Pano360Mode::Off) {
            w.field("pano_mode", (int)s.pano_mode);
            w.field("pano_read", (int)s.pano_read);
        }
        // A dual fisheye's own stitch, "as recorded" included.
        if (!s.pano_follows && s.pano_mode == app::Pano360Mode::Off) w.field("stitch", (int)s.stitch);
        if (s.pano_size > 0) w.field("pano_size", s.pano_size);
        w.field("lut", s.lut);
        w.key("stencil");
        write_stencil(w, s.stencil);
        if (!s.stencil_follow.empty()) {
            w.key("stencil_follow").object();
            for (const auto& [camera, follow] : s.stencil_follow)
                w.key(camera.c_str()).object().field("areas", follow.areas)
                    .field("share", follow.share).end();
            w.end();
        }
        if (s.color) {
            w.key("color");
            spirula::write_image_color(w, *s.color);
        }
        w.field("sequential", s.sequential);
        w.field("imu", s.use_imu);
        w.field("gps", s.use_gps);
        w.field("camera_model", s.camera_model);
        w.field("focal_factor", s.focal_factor);
        w.field("lens_exact", s.lens_exact);
        w.field("rig", s.rig);
        w.field("rig_dual_fisheye", s.rig_dual_fisheye);
        bool any_prior = false;
        for (const auto& [lens, prior] : s.lens_priors) any_prior = any_prior || !prior.empty();
        if (any_prior) {
            w.key("lens_priors").object();
            for (const auto& [lens, prior] : s.lens_priors) {
                if (prior.empty()) continue;
                w.key(lens.c_str());
                write_lens_prior(w, prior);
            }
            w.end();
        }
        w.key("subcameras").array();
        for (const SubCamera& sc : s.subcameras) {
            w.object();
            w.field("rel", sc.rel);
            w.field("camera_model", sc.camera_model);
            w.field("focal_factor", sc.focal_factor);
            w.field("rig", sc.rig);
            w.field("rig_dual_fisheye", sc.rig_dual_fisheye);
            if (!sc.lens_prior.empty()) {
                w.key("lens_prior");
                write_lens_prior(w, sc.lens_prior);
            }
            w.end();
        }
        w.end();
        w.end();
    }
    w.end();
    w.key("clicks");
    write_clicks(w, in.clicks, workspace);
    if (in.scans) {
        w.key("scans").object().field("photos", in.scans->photos)
            .field("in_frame", in.scans->in_frame).field("keep_poses", in.scans->keep_poses);
        w.key("rows").array();
        for (const RecordedScan& scan : in.scans->rows) {
            w.object().field("path", spirula::relative_to_dir(scan.path, workspace));
            if (scan.bag)
                w.field("lidar", scan.select.lidar).field("lidar_imu", scan.select.lidar_imu)
                    .field_raw("clip_start", json_number_exact(scan.clip_start))
                    .field_raw("clip_end", json_number_exact(scan.clip_end));
            w.key("stencil");
            write_stencil(w, scan.stencil);
            w.key("stencil_follow").object();
            for (const auto& [camera, follow] : scan.stencil_follow)
                w.key(camera.c_str()).object().field("areas", follow.areas)
                    .field("share", follow.share).end();
            w.end().end();
        }
        w.end().end();
    }
    w.end();
    return w.str();
}

JsonValue mask_record_inputs(const std::string& draft, const PrepJob& job,
                             const std::string& workspace) {
    if (draft.empty()) return {};
    JsonValue inputs = json_parse(draft);
    JsonWriter clicks(false);
    write_clicks(clicks, job.mask_clicks, workspace);
    set(inputs, "clicks", json_parse(clicks.str()));
    return inputs;
}

RecordInputs decode_record_inputs(const JsonValue& v,
                                  const std::string& workspace) {
    RecordInputs out;
    if (const JsonValue* scans = v.find("scans"); scans && scans->is_object()) {
        RecordedScans& saved = out.scans.emplace();
        saved.photos = !scans->find("photos") || scans->find("photos")->as_bool();
        saved.in_frame = scans->find("in_frame") && scans->find("in_frame")->as_bool();
        saved.keep_poses = !scans->find("keep_poses") || scans->find("keep_poses")->as_bool();
        if (const JsonValue* rows = scans->find("rows"); rows && rows->is_array())
            for (const JsonValue& r : rows->arr) {
                RecordedScan scan;
                scan.path = spirula::resolve_from_dir(text(r, "path"), workspace,
                                                      /*fallback_sibling_filename=*/true);
                if (scan.path.empty()) continue;
                scan.bag = r.find("lidar") != nullptr;
                if (scan.bag) {
                    scan.select.lidar = text(r, "lidar");
                    if (r.find("lidar_imu")) scan.select.lidar_imu = text(r, "lidar_imu");
                    scan.clip_start = r.get_double("clip_start", 0.0);
                    scan.clip_end = r.get_double("clip_end", 0.0);
                }
                if (const JsonValue* stencil = r.find("stencil"); stencil && stencil->is_object())
                    scan.stencil = read_stencil(*stencil);
                if (const JsonValue* follows = r.find("stencil_follow"); follows && follows->is_object())
                    for (const auto& [camera, f] : follows->obj)
                        if (const JsonValue* areas = f.find("areas"))
                            scan.stencil_follow[camera] = {(int)f.get_double("share", 0.0), areas->as_bool()};
                saved.rows.push_back(std::move(scan));
            }
    }
    if (const JsonValue* rows = v.find("rows"); rows && rows->is_array())
        for (const JsonValue& r : rows->arr) {
            PrepInput s;
            s.path = spirula::resolve_from_dir(text(r, "path"), workspace,
                                              /*fallback_sibling_filename=*/true);
            s.is_video = r.find("is_video") && r.find("is_video")->as_bool();
            if (const JsonValue* bag = r.find("bag"); bag && bag->is_object()) {
                s.is_bag = s.is_video = true;
                if (const JsonValue* topics = bag->find("topics"); topics && topics->is_array())
                    for (const JsonValue& t : topics->arr)
                        if (t.type == JsonValue::Type::String) s.bag.topics.push_back(t.str);
                s.bag.imu = bag->find("imu") ? text(*bag, "imu") : std::string("auto");
                s.bag.gps = bag->find("gps") ? text(*bag, "gps") : std::string("auto");
                s.bag.lidar = bag->find("lidar") ? text(*bag, "lidar") : std::string("auto");
                s.bag.lidar_imu = bag->find("lidar_imu") ? text(*bag, "lidar_imu") : std::string("auto");
                s.bag.calibration = !bag->find("calibration") || bag->find("calibration")->as_bool();
                s.bag.rig = !bag->find("rig") || bag->find("rig")->as_bool();
                if (const JsonValue* models = bag->find("models"); models && models->is_object())
                    for (const auto& [folder, model] : models->obj)
                        if (model.type == JsonValue::Type::String) s.bag.models[folder] = model.str;
            }
            s.subdir = text(r, "subdir");
            s.fps = (float)r.get_double("fps", 0.0);
            out.has_motion = out.has_motion || r.find("motion");
            s.motion = std::clamp((int)r.get_double("motion", 0.0), kMotionOff,
                                  kMotionFirstShared + kRigShared - 1);
            s.track = std::clamp((int)r.get_double("track", 0.0), -1, 1);
            if (const float share = (float)r.get_double("track_overlap", 0.0); share > 0.0f)
                s.track_overlap = std::clamp(share, kTrackOverlapLow, kTrackOverlapHigh);
            s.clip_start = r.get_double("clip_start", 0.0);
            s.clip_end = r.get_double("clip_end", 0.0);
            s.active_lens = (int)r.get_double("active_lens", -1.0);
            const int pano_mode = (int)r.get_double("pano_mode", 0.0);
            if (pano_mode > 0 && pano_mode <= (int)app::Pano360Mode::Equirect) {
                s.pano_mode = (app::Pano360Mode)pano_mode;
                s.pano_read = (app::Pano360Read)std::clamp(
                    (int)r.get_double("pano_read", 0.0), 0, (int)app::Pano360Read::Sphere);
                s.pano_follows = false;
            }
            if (r.find("stitch")) {
                s.stitch = (app::Pano360Mode)std::clamp((int)r.get_double("stitch", 0.0), 0,
                                                        (int)app::Pano360Mode::Equirect);
                s.pano_follows = false;
            }
            s.pano_size = std::clamp((int)r.get_double("pano_size", 0.0), 0, 16384);
            s.lut = text(r, "lut");
            const JsonValue* stencil = r.find("stencil");
            out.has_stencil.push_back(stencil && stencil->is_object());
            if (out.has_stencil.back()) s.stencil = read_stencil(*stencil);
            if (const JsonValue* follows = r.find("stencil_follow"); follows && follows->is_object())
                for (const auto& [camera, f] : follows->obj) {
                    const double share = f.get_double("share", 0.0);
                    const JsonValue* areas = f.find("areas");
                    s.stencil_follow[camera] = {
                        share > 0 && share < std::numeric_limits<int>::max() ? (int)share : 0,
                        areas && areas->as_bool()};
                }
            if (const auto* color = r.find("color"); color && color->is_object()) {
                s.color = spirula::ImageColor{text(*color, "gamut"), std::nullopt};
                if (const auto* linear = color->find("linear"); linear && linear->type == JsonValue::Type::Bool)
                    s.color->linear = linear->b;
            }
            s.sequential = r.find("sequential") && r.find("sequential")->as_bool();
            s.use_imu = !r.find("imu") || r.find("imu")->as_bool();
            s.use_gps = !r.find("gps") || r.find("gps")->as_bool();
            s.camera_model = text(r, "camera_model");
            s.focal_factor = (float)r.get_double("focal_factor", 0.0);
            s.lens_exact = r.find("lens_exact") && r.find("lens_exact")->as_bool();
            s.rig = (int)r.get_double("rig", 0.0);
            s.rig_dual_fisheye =
                r.find("rig_dual_fisheye") && r.find("rig_dual_fisheye")->as_bool();
            if (const JsonValue* priors = r.find("lens_priors"); priors && priors->is_object())
                for (const auto& [lens, prior] : priors->obj)
                    if (prior.is_object()) s.lens_priors[lens] = read_lens_prior(prior);
            if (const JsonValue* subs = r.find("subcameras"); subs && subs->is_array())
                for (const JsonValue& c : subs->arr) {
                    SubCamera sc;
                    sc.rel = text(c, "rel");
                    sc.camera_model = text(c, "camera_model");
                    sc.focal_factor = (float)c.get_double("focal_factor", 0.0);
                    sc.rig = (int)c.get_double("rig", 0.0);
                    sc.rig_dual_fisheye = c.find("rig_dual_fisheye") &&
                                          c.find("rig_dual_fisheye")->as_bool();
                    if (const JsonValue* prior = c.find("lens_prior"); prior && prior->is_object())
                        sc.lens_prior = read_lens_prior(*prior);
                    s.subcameras.push_back(std::move(sc));
                }
            out.rows.push_back(std::move(s));
        }
    if (const JsonValue* clicks = v.find("clicks"); clicks && clicks->is_array())
        for (const JsonValue& c : clicks->arr) {
            MaskClick k;
            k.x = (float)c.get_double("x", 0.0);
            k.y = (float)c.get_double("y", 0.0);
            k.positive = !c.find("positive") || c.find("positive")->as_bool(true);
            k.object = (int)c.get_double("object", 0.0);
            k.frame = (long long)c.get_double("frame", 0.0);
            k.position = (float)c.get_double("position", 0.0);
            k.source = spirula::resolve_from_dir(text(c, "source"), workspace,
                                                 /*fallback_sibling_filename=*/true);
            k.camera = text(c, "camera");
            out.clicks.push_back(std::move(k));
        }
    return out;
}

std::vector<std::string> read_legacy_stamp(const std::string& workspace,
                                           const char* file) {
    std::vector<std::string> args;
    if (workspace.empty()) return args;
    std::ifstream f(fs::path(workspace) / file, std::ios::binary);
    if (!f) return args;
    auto unescape = [](const std::string& s) {
        std::string out;
        for (size_t i = 0; i < s.size(); i++) {
            if (s[i] != '\\' || i + 1 >= s.size()) {
                out += s[i];
                continue;
            }
            const char c = s[++i];
            out += c == 'n' ? '\n' : c == 'r' ? '\r' : c;
        }
        return out;
    };
    for (std::string s; std::getline(f, s);) {
        while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back();
        args.push_back(unescape(s));
    }
    return args;
}

}  // namespace gui
