// dataset_plan -- which steps of a dataset run are reused and which redone
// (app/gui/DatasetPlan.h), against records written into a scratch workspace
// the way a run writes them.

#include "app/LidarDataset.h"
#include "app/gui/ColmapRunner.h"
#include "app/gui/DatasetPlan.h"
#include "app/gui/SfmRunner.h"
#include "data/rosbag/BagScan.h"
#include "data/Json.h"
#include "sfm/core/Resume.h"
#include "dense/Artifact.h"
#include "data/JsonWrite.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <memory>
#include <set>
#include <sstream>
#include <string>

namespace fs = std::filesystem;
using namespace gui;

namespace {

// The blur rule at `px` (0 off), `by_hand` with the pause.
void skip_blurry(PrepJob& job, float px, bool by_hand = false) {
    job.skip_blurry = px > 0.0f;
    job.blur_px = px > 0.0f ? px : job.blur_px;
    job.blur_review = by_hand;
}

int g_failures = 0;

void expect(bool ok, const std::string& what) {
    std::printf("%s  %s\n", ok ? "ok  " : "BAD ", what.c_str());
    if (!ok) g_failures++;
}

void touch(const fs::path& p) {
    fs::create_directories(p.parent_path());
    std::ofstream(p) << "x";
}

void write_cloud(const fs::path& p) {
    fs::create_directories(p.parent_path());
    std::ofstream(p) << "ply\nformat ascii 1.0\nelement vertex 1\nproperty float x\nproperty float y\n"
                        "property float z\nend_header\n0 0 0\n";
}

// A dual-fisheye clip, the way the panel hands it over once probed.
PrepInput insv() {
    PrepInput in;
    in.path = "/captures/walk.insv";
    in.is_video = true;
    in.video_tracks = 2;
    in.rig = kRigOwn;
    in.camera_model = "thin-prism-fisheye";
    return in;
}

SfmJob video_job(const fs::path& ws) {
    SfmJob j;
    j.prep.workspace = ws.string();
    j.prep.inputs = {insv()};
    j.prep.video_fps = 2.0f;
    j.prep.mask_enable = true;
    j.prep.mask_prompt = "person";
    j.prep.mask_feature_prompt = "sky";
    j.prep.mask_model_path = "/cache/sam3.pt";
    j.prep.mask_detector_path = "/cache/gdino.onnx";
    j.camera_model = "thin-prism-fisheye";
    j.camera_mode = 1;
    return j;
}

// What a finished run over `job` leaves: the folders, and the record.
void build(const fs::path& ws, const SfmJob& job, const std::string& settings = "{}",
           const std::vector<PrepInput>* editable = nullptr) {
    fs::remove_all(ws);
    for (const char* cam : {"cam0", "cam1"})
        for (const char* f : {"00010.jpg", "00020.jpg", "00030.jpg"}) {
            touch(ws / "images" / cam / f);
            touch(ws / "masks" / cam / (std::string(f) + ".png"));
        }
    touch(ws / "sparse" / "0" / "cameras.bin");
    const bool all[kNumSteps] = {true, true, true, true};
    const auto& rows = editable ? *editable : job.prep.inputs;
    const auto inputs = encode_record_inputs({rows, job.prep.mask_clicks}, ws.string());
    write_record_settings(ws.string(), settings, inputs, all);
    StepRecorder rec(ws.string(), DatasetRecord{}, {settings, inputs});
    rec.begin(Step::Frames, frames_fields(job.prep));
    std::vector<PrepCapture> captures;
    for (const PrepInput& in : job.prep.inputs)
        if (in.is_video)
            captures.push_back(
                {in.subdir, fs::absolute(in.path).lexically_normal().generic_string(), 0.0, true});
    rec.finish(Step::Frames, captures);
    rec.begin_masks(job.prep);
    rec.finish(Step::Masks);
    rec.begin(Step::Model, model_fields(job));
    rec.finish(Step::Model);
}

DatasetPlan plan(const SfmJob& job, const PlanRequest& req = {}) {
    const WorkspaceState st = probe_workspace(job.prep.workspace, job.prep.inputs);
    const DatasetRecord rec = read_plan_record(job.prep.workspace, job.prep);
    return plan_dataset(plan_job(job), st, rec, req);
}

// The same dataset's images/ dropped back on the panel: the photo folder the
// panel makes of it, with the rows restored from the record.
SfmJob dropped_images(const fs::path& ws, const SfmJob& built) {
    SfmJob j = built;
    PrepInput in;
    in.path = (ws / "images").string();
    in.mask_dir = (ws / "masks").string();
    in.camera_model = "opencv";
    for (const char* cam : {"cam0", "cam1"}) {
        SubCamera sc;
        sc.rel = cam;
        sc.camera_model = "opencv";
        in.subcameras.push_back(sc);
    }
    j.prep.inputs = {in};
    j.prep.video_fps = 5.0f;   // a rate no photo is extracted at
    j.camera_model = "opencv";
    restore_record_inputs(read_dataset_record(ws.string()), j.prep, j.camera_model);
    return j;
}

}  // namespace

int main() {
    const fs::path ws = fs::temp_directory_path() / "spirula_dataset_plan_test";
    const SfmJob made = video_job(ws);

    {
        const fs::path dir = ws.string() + "_tmp_neighbour";
        fs::create_directories(dir);
        const fs::path mine = dir / (std::string(kDatasetRecordFile) + ".tmp");
        std::ofstream(mine) << "mine";
        const bool all[kNumSteps] = {true, true, true, true};
        write_record_settings(dir.string(), "{}", "{}", all);
        expect(fs::exists(mine) && fs::file_size(mine) == 4 && fs::exists(dir / kDatasetRecordFile),
               "writing the record leaves a .tmp of the same name alone");
        fs::remove_all(dir);
    }

    {
        SfmJob workers = made;
        expect(workers.prep.inference_devices.empty() &&
                   workers.geometry.worker_devices.empty(),
               "worker scheduling defaults to serial before GPU selection");
        workers.prep.inference_devices = "uuid:00112233445566778899aabbccddeeff";
        workers.geometry.worker_devices = workers.prep.inference_devices;
        expect(frames_fields(made.prep) == frames_fields(workers.prep) &&
                   masks_fields(made.prep) == masks_fields(workers.prep) &&
                   geometry_fields(made.geometry) == geometry_fields(workers.geometry),
               "GPU routing does not change output recipes");
    }

    {
        SfmJob color_job = made;
        auto& inputs = color_job.prep.inputs;
        inputs[0].subdir = "cam";
        inputs.push_back(inputs[0]);
        inputs[1].path += "2";
        inputs[1].subdir = "cam2";
        color_job.prep.image_gamut = "Rec.709";
        color_job.prep.image_is_linear = true;
        const auto before = plan_job(color_job);
        const auto frames = frames_fields(color_job.prep);
        const auto masks = masks_fields(color_job.prep);
        inputs[0].color = spirula::ImageColor{"Rec.2020", false};
        inputs[1].color = spirula::ImageColor{};
        const auto now = plan_job(color_job);
        expect(frames == frames_fields(color_job.prep) &&
                   masks != masks_fields(color_job.prep) && before.model != now.model &&
                   geometry_fields(before.geometry) != geometry_fields(now.geometry) &&
                   dense_fields(before.dense) != dense_fields(now.dense),
               "source color changes analysis without changing frame extraction");

        const auto saved = encode_record_inputs({inputs, {}}, ws.string());
        DatasetRecord rec;
        rec.inputs = json_parse(saved);
        inputs[0].color.reset();
        inputs[1].color.reset();
        restore_record_inputs(rec, color_job.prep, color_job.camera_model);
        expect(inputs[0].color && inputs[0].color->gamut == "Rec.2020" &&
                   inputs[0].color->linear == false && inputs[1].color &&
                   inputs[1].color->gamut.empty() && !inputs[1].color->linear,
               "source colors preserve display overrides and file defaults across restore");

        auto colors = spirula::read_image_colors(json_parse(
            spirula::write_image_colors(source_colors(color_job.prep))));
        const auto* nested = spirula::image_color_for(colors, "cam/lens/frame.jpg");
        const auto* separate = spirula::image_color_for(colors, "cam2/frame.jpg");
        expect(nested && nested->gamut == "Rec.2020" && nested->linear == false &&
                   separate && separate->gamut.empty() && !separate->linear &&
                   !spirula::image_color_for(colors, "camera/frame.jpg"),
               "folder colors match nested images and respect directory boundaries");
    }

    {
        SfmJob job = made;
        PrepInput video = insv();
        video.color = spirula::ImageColor{"Rec.2020", true};
        PrepInput photos;
        photos.path = "photos";
        photos.detected_color = {"Rec.2020", true};
        job.prep.inputs = {video, photos};
        auto point = resolve_point_color(job, job.prep.inputs);
        expect(point.gamut == "Rec.2020" && point.linear == true,
               "automatic point color uses shared source settings, including metadata");
        job.prep.inputs[1].color = spirula::ImageColor{"ACEScg", true};
        point = resolve_point_color(job, job.prep.inputs);
        expect(point.gamut == "Rec.709" && point.linear == true,
               "automatic point color falls back only for fields that disagree");
        job.point_color = {"DCI-P3", false};
        point = resolve_point_color(job, job.prep.inputs);
        expect(point.gamut == "DCI-P3" && point.linear == false,
               "manual point settings override both automatic fields");
    }

    // ---- which LUT a row's frames go through ---------------------------------
    {
        std::vector<PrepInput> rows(5);
        for (PrepInput& r : rows) r.is_video = true;
        rows[0].lut_detected = "builtin:dji-dlog-m";
        expect(input_lut(rows, 0) == "builtin:dji-dlog-m" && input_lut(rows, 1).empty(),
               "a detected LUT stays with its own file");
        rows[0].lut = "a.cube";
        rows[2].lut_detected = "builtin:gopro-gplog";
        rows[3].lut = kLutNone;
        expect(input_lut(rows, 0) == "a.cube" && input_lut(rows, 1) == "a.cube" &&
                   input_lut(rows, 2) == "builtin:gopro-gplog" && input_lut(rows, 3).empty() &&
                   input_lut(rows, 4).empty(),
               "a choice carries down until a file says otherwise or a row says none");
        SfmJob a = made, b = made;
        b.prep.inputs[0].lut_detected = "builtin:dji-dlog-m";
        const StepFields fb = frames_fields(b.prep);
        bool verbatim = false;
        for (const StepField& f : fb)
            verbatim = verbatim || (f.key == "lut" && f.value == "builtin:dji-dlog-m");
        expect(!(frames_fields(a.prep) == fb) && verbatim,
               "a detected LUT is part of the frames, named as it is");
    }

    {
        // Masks that came to nothing (a border found nowhere) are made all the same.
        const fs::path none_ws = fs::temp_directory_path() / "spirula_dataset_plan_none";
        SfmJob j = made;
        j.prep.workspace = none_ws.string();
        build(none_ws, j);
        fs::remove_all(none_ws / "masks");
        expect(plan(j)[Step::Masks].act == Act::Run, "masks gone from disk are made again");
        StepRecorder again(none_ws.string(), read_dataset_record(none_ws.string()));
        again.begin_masks(j.prep);
        again.finish(Step::Masks);
        again.begin(Step::Model, model_fields(j));
        again.finish(Step::Model);
        const DatasetPlan p = plan(j);
        expect(p[Step::Masks].act == Act::Reuse && p[Step::Model].act == Act::Reuse,
               "masks that wrote nothing are kept, and the model on them");
        fs::remove_all(none_ws);
    }

    {
        // A record from before the mask size cap was retired still names it.
        const fs::path cap_ws = fs::temp_directory_path() / "spirula_dataset_plan_cap";
        SfmJob j = made;
        j.prep.workspace = cap_ws.string();
        build(cap_ws, j);
        const fs::path file = cap_ws / kDatasetRecordFile;
        JsonValue root = json_parse_file(file.string());
        JsonValue cap;
        cap.type = JsonValue::Type::Array;
        for (const char* v : {"mask_max_size", "", "1600"}) {
            JsonValue e;
            e.type = JsonValue::Type::String;
            e.str = v;
            cap.arr.push_back(e);
        }
        for (auto& [k, steps] : root.obj)
            for (auto& [name, step] : steps.obj)
                for (auto& [key, fields] : step.obj)
                    if (k == "steps" && name == "masks" && key == "fields") fields.arr.push_back(cap);
        JsonWriter w;
        json_write(w, root);
        std::ofstream(file, std::ios::binary | std::ios::trunc) << w.str();
        expect(read_dataset_record(cap_ws.string()).step(Step::Masks).fields.size() ==
                   masks_fields(j.prep).size() + 1,
               "the old record names the size cap");
        expect(plan(j)[Step::Masks].act == Act::Reuse, "masks made under the size cap are kept");
        fs::remove_all(cap_ws);
    }

    // ---- the fields --------------------------------------------------------
    {
        SfmJob a = made, b = made;
        b.prep.video_fps = 3.0f;
        expect(!(frames_fields(a.prep) == frames_fields(b.prep)),
               "a video's rate is part of its frames");
        b = made;
        b.prep.inputs[0].clip_start = 12.5;
        expect(!(frames_fields(a.prep) == frames_fields(b.prep)),
               "a video's clip is part of its frames");
        SfmJob c = b;
        c.prep.inputs[0].clip_end = 40.0;
        expect(!(frames_fields(b.prep) == frames_fields(c.prep)),
               "... and so is where it ends");
        b = made;
        b.prep.mask_prompt = "person; car";
        expect(frames_fields(a.prep) == frames_fields(b.prep),
               "a mask prompt is not part of the frames");
        {
            SfmJob t = made;
            t.prep.track_camera = true;
            t.prep.inputs[0].path = "/captures/phone.mp4";
            t.prep.inputs[0].video_tracks = 1;
            t.prep.inputs[0].camera_model = "opencv";
            SfmJob fish = t, off = t;
            fish.prep.inputs[0].camera_model = "opencv-fisheye";
            off.prep.inputs[0].track_factory = false;
            expect(!(frames_fields(t.prep) == frames_fields(fish.prep)) &&
                       !(frames_fields(t.prep) == frames_fields(off.prep)),
                   "a tracked video's lens model and factory switch are part of its frames");
            SfmJob pin = t, prism = t;
            pin.prep.inputs[0].camera_model = "pinhole";
            prism.prep.inputs[0].camera_model = "thin-prism-fisheye";
            expect(!(frames_fields(t.prep) == frames_fields(pin.prep)) &&
                       !(frames_fields(fish.prep) == frames_fields(prism.prep)),
                   "... whichever model it changes to");
            SfmJob untracked = made, untracked_fish = made;
            untracked_fish.prep.inputs[0].camera_model = "opencv";
            expect(frames_fields(untracked.prep) == frames_fields(untracked_fish.prep),
                   "... but an untracked video's frames do not depend on it");
        }
        {
            // A MAX 2 at 8K read with one lens or two: other frames, whichever said so.
            SfmJob cube = made, one = made;
            PrepInput& in = cube.prep.inputs[0];
            in.path = "/captures/max2.360";
            in.pano360.track_w = 5952;
            in.pano360.track_h = in.pano360.face = 1920;
            in.pano360.strip = 96;
            cube.prep.pano.mode = app::Pano360Mode::Faces;
            one.prep = cube.prep;
            one.prep.inputs[0].pano360.lenses = 1;
            expect(!(frames_fields(cube.prep) == frames_fields(one.prep)),
                   "the lenses read are part of the frames");
            SfmJob asked = cube;
            asked.prep.pano.read = app::Pano360Read::Eac;
            expect(frames_fields(cube.prep) == frames_fields(asked.prep),
                   "... not whether they were asked for");
        }
        PrepJob photos;
        photos.workspace = ws.string();
        PrepInput p;
        p.path = "/photos";
        photos.inputs = {p};
        PrepJob faster = photos;
        faster.video_fps = 6.0f;
        faster.photo_import = PhotoImport::Copy;
        expect(frames_fields(photos) == frames_fields(faster),
               "a folder of photos does not depend on the video rate or import mode");
    }

    // ---- the blur rule and a video's frames ---------------------------------
    {
        SfmJob on = made, every = made, every_on = made;
        skip_blurry(on.prep, 8.0f);
        expect(!(frames_fields(made.prep) == frames_fields(on.prep)),
               "video: a blur threshold is part of the frames");
        SfmJob still = on;
        still.prep.similar_bits = 6;
        expect(!(frames_fields(on.prep) == frames_fields(still.prep)),
               "video: so is a similarity threshold");
        SfmJob alone = on;
        alone.prep.blur_neighbour = false;
        expect(!(frames_fields(on.prep) == frames_fields(alone.prep)),
               "video: and whether a skipped frame keeps a neighbour");
        every.prep.video_fps = every_on.prep.video_fps = 0.0f;
        skip_blurry(every_on.prep, 8.0f);
        every_on.prep.similar_bits = 6;
        expect(frames_fields(every.prep) == frames_fields(every_on.prep),
               "video: every frame is every frame, so the rule is not part of those");
    }

    // ---- the blur rule sorts photographs as it does video frames ---------------
    {
        const fs::path pw = ws.string() + "_photos";
        SfmJob off;
        off.prep.workspace = pw.string();
        PrepInput p;
        p.path = "/photos";
        off.prep.inputs = {p};
        off.camera_model = "opencv";
        SfmJob on = off, hand = off, in_place = off;
        skip_blurry(on.prep, 8.0f);
        skip_blurry(hand.prep, 8.0f, true);
        hand.prep.blur_px = on.prep.blur_px;
        skip_blurry(in_place.prep, 8.0f);
        in_place.prep.photo_import = PhotoImport::InPlace;
        expect(!(frames_fields(off.prep) == frames_fields(on.prep)),
               "photos: a blur threshold is part of the frames");
        expect(!(frames_fields(on.prep) == frames_fields(hand.prep)),
               "photos: the same threshold set by hand is another run, one that pauses");
        SfmJob there = off;
        there.prep.photo_import = PhotoImport::InPlace;
        expect(frames_fields(there.prep) == frames_fields(in_place.prep),
               "photos read where they are are never sorted, so the rule is not theirs");

        fs::remove_all(pw);
        touch(pw / "images" / "a.jpg");
        touch(pw / "sparse" / "0" / "cameras.bin");
        StepRecorder rec(pw.string(), DatasetRecord{});
        for (Step s : {Step::Frames, Step::Masks, Step::Model}) {
            rec.begin(s, s == Step::Frames  ? frames_fields(on.prep)
                         : s == Step::Masks ? masks_fields(on.prep)
                                            : model_fields(on));
            rec.finish(s);
        }
        const DatasetPlan same = plan(on);
        expect(same[Step::Frames].act == Act::Reuse && same[Step::Model].act == Act::Reuse,
               "photos: the same threshold keeps the frames and the reconstruction");
        SfmJob tighter = on;
        skip_blurry(tighter.prep, 5.0f);
        const DatasetPlan t = plan(tighter);
        expect(t[Step::Frames].act == Act::Reuse && t[Step::Frames].sort &&
                   t[Step::Model].act == Act::Reuse && !t.ask(),
               "photos: a tighter threshold only leaves more of the same frames out, "
               "so it sorts them where they lie and keeps the reconstruction");
        std::ofstream(pw / kSkippedListFile, std::ios::binary)
            << "# " << blur_rule_text(tighter.prep) << "\n";
        expect(!plan(tighter)[Step::Frames].sort && plan(on)[Step::Frames].sort &&
                   plan(on)[Step::Model].act == Act::Reuse,
               "photos: sorted by it already there is nothing to do, and going back to "
               "the rule they were made with sorts again without making anything");
        fs::remove(pw / kSkippedListFile);
        SfmJob looser = on;
        skip_blurry(looser.prep, 10.0f);
        const DatasetPlan q = plan(looser);
        expect(q[Step::Frames].act == Act::Redo && q[Step::Model].act == Act::Redo && q.ask(),
               "photos: a looser threshold wants frames the dataset never had: made again");
        const DatasetPlan none = plan(off);
        expect(none[Step::Frames].act == Act::Redo && none[Step::Model].act == Act::Redo,
               "photos: so does turning the rule off, which brings the ones left out back");
    }

    // ---- a fresh run over a built dataset -------------------------------------
    build(ws, made);
    {
        SfmJob blur = made;
        skip_blurry(blur.prep, 8.0f);
        const DatasetPlan b = plan(blur);
        expect(b[Step::Frames].act == Act::Reuse && b[Step::Frames].sort &&
                   b[Step::Masks].act == Act::Reuse && b[Step::Model].act == Act::Reuse &&
                   !b.ask(),
               "turning the blur rule on over a dataset made without it sorts the frames "
               "where they lie: nothing is made again and nothing is asked");
        std::ofstream(ws / kSkippedListFile, std::ios::binary)
            << "# " << blur_rule_text(blur.prep) << "\n00020.jpg\n";
        expect(!plan(blur)[Step::Frames].sort, "sorted by that rule already: nothing to do");
        SfmJob tighter = blur;
        skip_blurry(tighter.prep, 5.0f);
        expect(plan(tighter)[Step::Frames].sort && plan(made)[Step::Frames].sort &&
                   plan(made)[Step::Model].act == Act::Reuse,
               "another threshold sorts again, and so does turning the rule off, "
               "which brings the frames back");
        SfmJob faster = blur;
        faster.prep.video_fps = 3.0f;
        const DatasetPlan f = plan(faster);
        expect(f[Step::Frames].act == Act::Redo && !f[Step::Frames].sort && f.ask(),
               "a change that is not the rule's still makes the frames again");
        fs::remove(ws / kSkippedListFile);
    }
    {
        const DatasetPlan p = plan(made);
        expect(p[Step::Frames].act == Act::Reuse && p[Step::Masks].act == Act::Reuse &&
                   p[Step::Model].act == Act::Reuse && !p.ask(),
               "the same settings reuse every step");
        expect(p[Step::Geometry].act == Act::None, "geometry off is not a step");
    }
    {
        const fs::path w = ws.string() + "_ambiguous";
        SfmJob j = video_job(w);
        build(w, j);
        StepRecorder rec(w.string(), read_dataset_record(w.string()));
        rec.begin(Step::Frames, frames_fields(j.prep));
        rec.finish(Step::Frames);
        const DatasetPlan p = plan(j);
        expect(p[Step::Frames].act == Act::Redo && !p[Step::Frames].can_keep && p.ask(),
               "completed video frames without recorded timing must be extracted again");
        PlanRequest keep;
        keep.keep_built = true;
        const DatasetPlan preserved = plan(j, keep);
        expect(!preserved[Step::Frames].can_keep && preserved.ask() &&
                   recorded_captures(w.string(), j.prep).empty(),
               "preserving ambiguous video frames is unavailable and still needs authorization");
        PlanRequest redo;
        redo.redo_frames = true;
        redo.keep_built = true;
        const DatasetPlan authorized = plan(j, redo);
        expect(authorized[Step::Frames].act == Act::Redo && !authorized.ask(),
               "explicit frame rebuilding takes precedence over a retained preservation choice");
        fs::remove_all(w);
    }
    {
        const fs::path w = ws.string() + "_source_identity";
        const fs::path source = ws.string() + "_source.mp4";
        touch(source);
        SfmJob j = video_job(w);
        j.prep.inputs[0].path = source.string();
        std::string error;
        expect(snapshot_frame_sources(j.prep, error), "source identity: snapshot the video");
        build(w, j);
        // A record from before the content hash was dropped still carries one.
        StepRecord frames = read_dataset_record(w.string()).step(Step::Frames);
        for (const StepField& f : StepFields(frames.fields))
            if (f.key == "source_inventory")
                frames.fields.push_back({"source_content", f.scope, std::string(64, '0')});
        write_step_record(w.string(), Step::Frames, frames);
        expect(plan(j)[Step::Frames].act == Act::Reuse, "identified unchanged source reuses frames");
        SfmJob panel = j;
        panel.prep.source_identity.clear();
        expect(plan(panel)[Step::Frames].act == Act::Reuse,
               "the panel's own look at an unchanged source reuses frames");
        const auto stamp = fs::last_write_time(source);
        std::ofstream(source) << "y";
        fs::last_write_time(source, stamp + std::chrono::seconds(1));
        expect(snapshot_frame_sources(j.prep, error), "source identity: snapshot replacement");
        PlanRequest keep;
        keep.keep_built = true;
        const DatasetPlan changed = plan(j, keep);
        expect(changed[Step::Frames].act == Act::Redo && !changed[Step::Frames].can_keep &&
                   changed.ask() && makes(changed[Step::Masks].act) &&
                   makes(changed[Step::Model].act),
               "a replaced source invalidates frames and their dependents");
        PlanRequest redo;
        redo.redo_frames = true;
        expect(!plan(j, redo).ask(), "explicit extraction authorizes source invalidation");
        fs::remove_all(w);
        fs::remove(source);
    }
    {
        const fs::path source = ws.string() + "_split_bag";
        fs::create_directories(source);
        std::ofstream(source / "metadata.yaml")
            << "rosbag2_bagfile_information:\n  relative_file_paths: [first.db3, second.db3]\n";
        touch(source / "first.db3");
        touch(source / "second.db3");
        SfmJob j = video_job(ws);
        PrepInput& in = j.prep.inputs[0];
        in.is_bag = true;
        in.path = (source / "first.db3").string();
        auto identity = [&] { return frame_source_identity(j.prep, in); };
        const std::string original = identity();
        std::ofstream(source / "second.db3", std::ios::app) << "more frames";
        const std::string changed = identity();
        expect(!original.empty() && !changed.empty() && changed != original,
               "a sibling segment changes the frame identity of a selected bag file");
        std::ofstream(source / "second.db3-wal") << "more rows";
        expect(identity() != changed, "a sibling WAL changes the bag's frame identity");
        in.path = source.string();
        const std::string folder = identity();
        std::ofstream(source / "unrelated.txt") << "notes";
        expect(!folder.empty() && identity() == folder,
               "a file outside the rosbag inventory is ignored");
        fs::remove_all(source);
    }
    {
        SfmJob scans = made;
        scans.lidar.clouds = {"/scan.e57"};
        scans.lidar.scanner_only = true;
        scans.geometry.enable = true;
        const DatasetPlan p = plan(scans);
        expect(p[Step::Model].act == Act::None && p[Step::Geometry].act == Act::None,
               "a scan's photographs at its poses: no reconstruction, no geometry step");
    }
    {
        SfmJob j = made;
        j.geometry.enable = true;
        const DatasetPlan p = plan(j);
        expect(p[Step::Geometry].act == Act::Run && p[Step::Model].act == Act::Reuse,
               "depth and normals are added without touching the model");
    }

    // ---- the dataset's own images/ dropped back in -----------------------------
    {
        SfmJob j = dropped_images(ws, made);
        j.geometry.enable = true;
        expect(frames_in_dataset(j.prep) && masks_in_dataset(j.prep),
               "the dropped images and masks are the dataset's own");
        expect(j.prep.inputs[0].subcameras[1].camera_model == "thin-prism-fisheye" ||
                   (j.prep.inputs[0].subcameras[1].camera_model.empty() &&
                    j.camera_model == "thin-prism-fisheye"),
               "each camera folder gets the lens the video's row gave it");
        const DatasetPlan p = plan(j);
        expect(p[Step::Frames].act == Act::Reuse && p[Step::Frames].why == Why::InDataset,
               "frames: in the dataset, whatever the video rate says");
        expect(p[Step::Masks].act == Act::Reuse, "masks: reused");
        std::string why;
        for (const FieldChange& c : p[Step::Model].changes)
            why += " " + c.key + "[" + c.scope + "] " + c.was + " -> " + c.now;
        expect(p[Step::Model].act == Act::Reuse && p[Step::Model].changes.empty(),
               "model: the same reconstruction, no change" + why);
        expect(p[Step::Geometry].act == Act::Run && !p.ask(),
               "only depth and normals run, and nothing is asked");
    }

    // ---- a dataset made from two videos, dropped back the same way ---------
    {
        const fs::path two = ws.string() + "_two";
        SfmJob j = video_job(two);
        PrepInput a = insv(), b;
        a.path = "/captures/a.insv";
        a.subdir = "a";
        b.path = "/captures/b.mp4";
        b.subdir = "b";
        b.is_video = true;
        b.video_tracks = 1;
        b.camera_model = "opencv";
        j.prep.inputs = {a, b};
        fs::remove_all(two);
        for (const char* cam : {"a/cam0", "a/cam1", "b"}) {
            touch(two / "images" / cam / "00010.jpg");
            touch(two / "masks" / cam / "00010.png");
        }
        touch(two / "sparse" / "0" / "cameras.bin");
        StepRecorder rec(two.string(), DatasetRecord{});
        for (Step s : {Step::Frames, Step::Masks, Step::Model}) {
            rec.begin(s, s == Step::Frames  ? frames_fields(j.prep)
                         : s == Step::Masks ? masks_fields(j.prep)
                                            : model_fields(j));
            if (s == Step::Frames)
                rec.finish(s, {{a.subdir, fs::absolute(a.path).lexically_normal().generic_string(),
                                 0.0, true},
                                {b.subdir, fs::absolute(b.path).lexically_normal().generic_string(),
                                 0.0, false}});
            else rec.finish(s);
        }
        SfmJob d = j;
        PrepInput in;
        in.path = (two / "images").string();
        in.mask_dir = (two / "masks").string();
        for (const char* cam : {"a/cam0", "a/cam1", "b"}) {
            SubCamera sc;
            sc.rel = cam;
            in.subcameras.push_back(sc);
        }
        d.prep.inputs = {in};
        restore_record_inputs(read_dataset_record(two.string()), d.prep, d.camera_model);
        const DatasetPlan p = plan(d);
        std::string why;
        for (const FieldChange& c : p[Step::Model].changes)
            why += " " + c.key + "[" + c.scope + "] " + c.was + " -> " + c.now;
        expect(p[Step::Model].act == Act::Reuse && p[Step::Model].changes.empty(),
               "two videos' frames dropped back: the same reconstruction" + why);
        fs::remove_all(two);
    }

    // ---- settings that do move ---------------------------------------------
    {
        SfmJob j = made;
        j.quality = 3;
        DatasetPlan p = plan(j);
        expect(p[Step::Model].act == Act::Redo && p[Step::Model].why == Why::Settings &&
                   p.ask(),
               "a quality change rebuilds, and asks first");
        PlanRequest keep;
        keep.keep_built = true;
        p = plan(j, keep);
        expect(p[Step::Model].act == Act::Keep && !p.ask(), "... or keeps it, when told to");
        PlanRequest redo;
        redo.redo_model = true;
        p = plan(made, redo);
        expect(p[Step::Model].act == Act::Redo && !p.ask(),
               "a rebuild that was asked for is not asked about");
    }
    {
        SfmJob j = made;
        j.prep.video_fps = 3.0f;
        j.geometry.enable = true;
        const DatasetPlan p = plan(j);
        expect(p[Step::Frames].act == Act::Redo && p[Step::Masks].act == Act::Redo &&
                   p[Step::Model].act == Act::Redo && p.ask(),
               "a new rate re-extracts, and everything under it follows");
    }
    {
        SfmJob j = made;
        j.prep.mask_dilate_ratio = 0.08f;
        const DatasetPlan p = plan(j);
        expect(p[Step::Masks].act == Act::Redo && p[Step::Masks].why == Why::Settings,
               "a mask setting redoes the masks");
        expect(p[Step::Model].act == Act::Reuse && p[Step::Model].masks_changed &&
                   !p.ask(),
               "... and keeps the reconstruction, noting it");
    }
    {
        SfmJob j = made;
        j.prep.inputs[0].camera_model = "opencv-fisheye";
        j.camera_model = "opencv-fisheye";
        const DatasetPlan p = plan(j);
        expect(p[Step::Model].act == Act::Redo && !p[Step::Model].changes.empty() &&
                   p[Step::Model].changes[0].key == "lens",
               "a lens change rebuilds, and says which folder");
    }

    // ---- what the record restores ------------------------------------------
    {
        const bool all[kNumSteps] = {true, true, true, true};
        const bool geometry_only[kNumSteps] = {false, false, false, true};
        const std::string rows = encode_record_inputs({made.prep.inputs, {}});
        write_record_settings(ws.string(), R"({"sfm_quality": 2, "geometry_max_size": 1064})",
                              rows, all);
        write_record_settings(ws.string(), R"({"sfm_quality": 3, "geometry_max_size": 512})",
                              rows, geometry_only);
        const DatasetRecord rec = read_dataset_record(ws.string());
        expect(rec.settings.get_double("sfm_quality", -1) == 2,
               "a run that kept the reconstruction does not speak for its settings");
        expect(rec.settings.get_double("geometry_max_size", -1) == 512,
               "... while the step it did make does");
    }

    // ---- interrupted steps -----------------------------------------------------
    {
        StepRecorder rec(ws.string(), read_dataset_record(ws.string()));
        rec.begin(Step::Frames, frames_fields(made.prep));
        const DatasetPlan p = plan(made);
        expect(p[Step::Frames].act == Act::Redo && p[Step::Frames].why == Why::Resume &&
                   !p[Step::Frames].can_keep,
               "interrupted video frames without timing are extracted again");
        expect(!p.ask(), "... without asking: nothing finished is lost with them");
        expect(p[Step::Model].act == Act::Redo,
               "... and the model built from the frames before them is not trusted");
    }

    // ---- a record from before the capture type and automatic pairing went ------
    build(ws, made);
    {
        DatasetRecord rec = read_dataset_record(ws.string());
        StepRecord old = rec.step(Step::Model);
        for (StepField& f : old.fields)
            if (f.key == "pairs") f.value = "auto";
        old.fields.push_back({"data_type", "", "video"});
        old.fields.push_back({"overlap", "", "10"});
        write_step_record(ws.string(), Step::Model, old);
        const DatasetPlan p = plan(made);
        expect(p[Step::Model].act == Act::Reuse && p[Step::Model].changes.empty(),
               "a model recorded with a capture type and automatic pairing is still current");
        SfmJob every = made;
        every.pairs = kPairsExhaustive;
        expect(plan(every)[Step::Model].act == Act::Redo, "... and another pairing still is not");
    }

    // ---- frames from while the frame cap was on by default ---------------------
    build(ws, made);
    {
        StepRecord old = read_dataset_record(ws.string()).step(Step::Frames);
        old.fields.push_back({"max_frames", "", "100000"});
        write_step_record(ws.string(), Step::Frames, old);
        expect(read_plan_record(ws.string(), made.prep).step(Step::Frames).fields ==
                   frames_fields(made.prep),
               "frames cut under the old default cap read as uncapped");
        SfmJob capped = made;
        capped.prep.max_frames = 500;
        expect(plan(capped)[Step::Frames].changes.size() == 1, "... and a cap set now is a change");
    }

    // ---- sequential-only settings under pair selection -------------------------
    build(ws, made);
    {
        SfmJob j = made;
        j.loop_closure = false;
        j.overlap = 20;
        expect(plan(j)[Step::Model].act == Act::Reuse,
               "loop closure and overlap change nothing under pair selection");
        DatasetRecord rec = read_dataset_record(ws.string());
        StepRecord old = rec.step(Step::Model);
        old.fields.push_back({"loop_closure", "", "on"});
        old.fields.push_back({"prefilter_sequential", "", "off"});
        write_step_record(ws.string(), Step::Model, old);
        const DatasetPlan p = plan(made);
        expect(p[Step::Model].act == Act::Reuse && p[Step::Model].changes.empty(),
               "... nor does a record that still lists them");
        SfmJob seq = made;
        seq.pairs = kPairsSequential;
        const StepFields f = model_fields(seq);
        expect(std::count_if(f.begin(), f.end(), [](const StepField& x) {
                   return x.key == "overlap" || x.key == "loop_closure";
               }) == 2,
               "... while sequential pairing records both");
    }

    // ---- "one shared camera" over several folders ------------------------------
    {
        auto mode_of = [](const SfmJob& j) {
            for (const StepField& x : model_fields(j))
                if (x.key == "camera_mode") return x.value;
            return std::string();
        };
        SfmJob flights = made;
        flights.camera_mode = 0;
        PrepInput photos;
        photos.path = "/captures/flights";
        for (const char* rel : {"DJI_0101", "DJI_0106"}) {
            SubCamera sc;
            sc.rel = rel;
            photos.subcameras.push_back(sc);
        }
        flights.prep.inputs = {photos};
        expect(mode_of(flights) == "single", "flight folders keep one shared camera");
        ColmapJob colmap;
        colmap.camera_mode = 0;
        std::string colmap_mode;
        for (const StepField& x : model_fields(colmap, flights.prep))
            if (x.key == "camera_mode") colmap_mode = x.value;
        expect(colmap_mode == "1", "... COLMAP, with no EXIF groups, still one per folder");
        SfmJob dual = made;
        dual.camera_mode = 0;
        expect(mode_of(dual) == "folder", "... a dual-lens file's lenses do not");
    }

    // ---- an option the panel edits off the table --------------------------------
    build(ws, made);
    {
        SfmJob j = made;
        j.options["prefilter-neighbors"] = "64";
        const StepFields f = model_fields(j);
        expect(std::any_of(f.begin(), f.end(), [](const StepField& x) {
                   return x.key == "prefilter_neighbors" && x.value == "64";
               }), "an option is a model field under its flag's name");
        expect(plan(j)[Step::Model].act == Act::Redo, "... so changing it rebuilds");
    }

    // ---- the reconstruction's own stages ---------------------------------------
    build(ws, made);
    {
        PlanRequest redo;
        redo.redo_model = true;
        DatasetPlan p = plan(made, redo);
        expect(p[ModelPart::Features].act == Act::Run && p[ModelPart::Matching].act == Act::Run &&
                   p[ModelPart::Mapping].act == Act::Redo &&
                   p[ModelPart::Align].act == Act::None,
               "nothing of `spirula sfm`'s to reuse: extract, match, map again");
        touch(ws / "features" / "cam0" / "00010.jpg.bin");
        touch(ws / "matches.bin");
        touch(ws / sfm::resume::kDir / sfm::resume::kExtractSig);
        touch(ws / sfm::resume::kDir / sfm::resume::kMatchSig);
        p = plan(made, redo);
        expect(p[ModelPart::Features].act == Act::Reuse &&
                   p[ModelPart::Matching].act == Act::Reuse &&
                   p[ModelPart::Mapping].act == Act::Redo &&
                   p[ModelPart::Mapping].why == Why::Requested,
               "reconstructing again on the same settings only maps again");
        expect(plan(made)[ModelPart::Mapping].act == Act::None,
               "a reused reconstruction runs none of its stages");
        std::ofstream(ws / sfm::resume::kDir / sfm::resume::kExtractSig)
            << "features=sift\n" << sfm::resume::kSignedImages << "/elsewhere/images\n";
        p = plan(made, redo);
        expect(p[ModelPart::Features].act == Act::Redo &&
                   p[ModelPart::Features].why == Why::Moved,
               "features extracted from images somewhere else are extracted again");
        std::ofstream(ws / sfm::resume::kDir / sfm::resume::kExtractSig)
            << "features=sift\n" << sfm::resume::kSignedImages << (ws / "images").string() << "\n";
        expect(plan(made, redo)[ModelPart::Features].act == Act::Reuse,
               "... and ones from these images are not");
        std::ofstream(ws / sfm::resume::kDir / sfm::resume::kExtractSig)
            << "features=sift\n" << sfm::resume::kSignedImages << "images\n";
        expect(plan(made, redo)[ModelPart::Features].act == Act::Reuse,
               "... and workspace-relative images=images is also reused");
        std::ofstream(ws / sfm::resume::kDir / sfm::resume::kExtractSig)
            << "features=sift\n" << sfm::resume::kSignedImages << "../other/images\n";
        expect(plan(made, redo)[ModelPart::Features].why == Why::Moved,
               "... while a different workspace-relative images folder is treated as moved");
        std::ofstream(ws / sfm::resume::kDir / sfm::resume::kExtractSig)
            << "features=sift\n" << sfm::resume::kSignedImages << "images\n";

        SfmJob j = made;
        j.features = (int)std::size(kSfmFeatures) - 1;
        p = plan(j);
        expect(p[ModelPart::Features].act == Act::Redo &&
                   p[ModelPart::Features].why == Why::Settings &&
                   p[ModelPart::Matching].why == Why::Features &&
                   p[ModelPart::Mapping].why == Why::Matches,
               "another frontend extracts again, and the stages after it follow");
        j = made;
        j.pairs = kPairsExhaustive;
        p = plan(j);
        expect(p[ModelPart::Features].act == Act::Reuse &&
                   p[ModelPart::Matching].act == Act::Redo &&
                   p[ModelPart::Matching].changes.size() == 1 &&
                   p[ModelPart::Matching].changes[0].key == "pairs" &&
                   p[ModelPart::Features].changes.empty(),
               "a pairing setting keeps the features and matches again, naming itself");
        j = made;
        j.prep.inputs[0].rig = kRigNone;
        p = plan(j);
        expect(p[ModelPart::Features].act == Act::Reuse &&
                   p[ModelPart::Matching].act == Act::Redo &&
                   p[ModelPart::Matching].why == Why::Settings,
               "a rig changes the pairs matched, so it matches again");
        j = made;
        j.mapper = 1;
        p = plan(j);
        expect(p[ModelPart::Matching].act == Act::Reuse &&
                   p[ModelPart::Mapping].act == Act::Redo &&
                   p[ModelPart::Mapping].why == Why::Settings,
               "a mapper setting only maps again");
        j = made;
        j.prep.inputs[0].use_gps = false;
        p = plan(j);
        expect(p[ModelPart::Features].act == Act::Reuse &&
                   p[ModelPart::Matching].act == Act::Redo &&
                   p[ModelPart::Matching].changes.size() == 1 &&
                   p[ModelPart::Matching].changes[0].key == "gps",
               "a video's GPS switched off matches again, naming itself");
        j = made;
        j.prep.inputs[0].sequential = true;
        p = plan(j);
        expect(p[ModelPart::Matching].act == Act::Redo &&
                   p[ModelPart::Matching].changes.size() == 1 &&
                   p[ModelPart::Matching].changes[0].key == "sequence" &&
                   p[ModelPart::Matching].changes[0].scope == "cam0,cam1",
               "a video's order, asked for, is its two lenses as one sequence");
        bool switches = false;
        for (const StepField& f : model_fields(made))
            switches = switches || f.key == "sequence" || f.key == "imu" || f.key == "gps";
        expect(!switches, "a video's order is off by default, and sensors left on add no field");
        j = made;
        j.prep.mask_dilate_ratio = 0.08f;
        p = plan(j, redo);
        expect(p[ModelPart::Features].act == Act::Redo &&
                   p[ModelPart::Features].why == Why::Masks &&
                   p[ModelPart::Matching].why == Why::Features,
               "new masks re-extract the images they cover");
        j = made;
        j.prep.video_fps = 3.0f;
        p = plan(j);
        expect(p[ModelPart::Features].why == Why::Frames &&
                   p[ModelPart::Features].lock == Lock::Frames,
               "new frames re-extract every image, and the old points cannot be kept");
    }

    // ---- stages the user keeps or runs against the plan ------------------------
    {
        PlanRequest keep_matches;
        keep_matches.parts[(int)ModelPart::Matching] = PartChoice::Keep;
        SfmJob j = made;
        j.prep.inputs[0].rig = kRigNone;
        DatasetPlan p = plan(j, keep_matches);
        expect(p[ModelPart::Matching].act == Act::Keep &&
                   p[ModelPart::Mapping].act == Act::Redo &&
                   p[ModelPart::Features].act == Act::Reuse,
               "a rig change can keep the matches and only map again");
        expect(p[ModelPart::Mapping].lock == Lock::Always,
               "... and mapping itself is never skipped on its own");

        j = made;
        j.features = 2;
        PlanRequest keep_features;
        keep_features.parts[(int)ModelPart::Features] = PartChoice::Keep;
        p = plan(j, keep_features);
        expect(p[ModelPart::Features].act == Act::Redo &&
                   p[ModelPart::Features].lock == Lock::Frontend,
               "feature points of another type are not kept");
        j = made;
        j.options["max-features"] = "1000";
        p = plan(j, keep_features);
        expect(p[ModelPart::Features].act == Act::Keep &&
                   p[ModelPart::Matching].act == Act::Reuse,
               "kept feature points keep the matches over them");

        PlanRequest both = keep_matches;
        p = plan(j, both);
        expect(p[ModelPart::Features].act == Act::Redo &&
                   p[ModelPart::Matching].act == Act::Redo &&
                   p[ModelPart::Matching].lock == Lock::Before,
               "matches over feature points made again are not kept");

        j = made;
        j.prep.inputs[0].camera_model = "opencv-fisheye";
        j.camera_model = "opencv-fisheye";
        p = plan(j, keep_matches);
        expect(p[ModelPart::Matching].act == Act::Redo &&
                   p[ModelPart::Matching].lock == Lock::Lens,
               "matches verified with another lens are not kept");

        PlanRequest force;
        force.redo_model = true;
        force.parts[(int)ModelPart::Matching] = PartChoice::Run;
        p = plan(made, force);
        expect(p[ModelPart::Features].act == Act::Reuse &&
                   p[ModelPart::Matching].act == Act::Redo &&
                   p[ModelPart::Matching].why == Why::Requested &&
                   p[ModelPart::Mapping].why == Why::Matches,
               "a current stage can be made again, and the ones after it follow");
        force.parts[(int)ModelPart::Matching] = PartChoice::Keep;
        force.parts[(int)ModelPart::Features] = PartChoice::Run;
        p = plan(made, force);
        expect(p[ModelPart::Features].act == Act::Redo &&
                   p[ModelPart::Matching].act == Act::Redo &&
                   p[ModelPart::Matching].lock == Lock::Before,
               "... and a stage after one that runs cannot be kept");
    }
    {
        SfmJob j = made;
        j.lidar.clouds = {"/scans/a.e57"};
        DatasetPlan p = plan(j);
        expect(p[Step::Model].act == Act::Reuse && p[ModelPart::Align].act == Act::Run &&
                   p[ModelPart::Features].act == Act::None,
               "scans added to a finished reconstruction: only the alignment runs");
        std::ofstream(ws / "sparse" / "0" / app::lidar::kAlignedMarker)
            << R"({"clouds": ["/scans/a.e57"], "mode": "auto"})";
        expect(plan(j)[ModelPart::Align].act == Act::Reuse,
               "an alignment to the same scans is reused");
        PlanRequest force;
        force.parts[(int)ModelPart::Align] = PartChoice::Run;
        p = plan(j, force);
        expect(p[ModelPart::Align].act == Act::Redo && p[ModelPart::Align].why == Why::Requested,
               "... unless it is asked for again");
        j.lidar.clouds.push_back("/scans/b.e57");
        expect(plan(j)[ModelPart::Align].act == Act::Redo, "... and redone for another scan");
        PlanRequest keep;
        keep.parts[(int)ModelPart::Align] = PartChoice::Keep;
        expect(plan(j, keep)[ModelPart::Align].act == Act::Keep,
               "... or kept, when the user says so");
        keep.redo_model = true;
        p = plan(j, keep);
        expect(p[ModelPart::Align].act == Act::Redo && p[ModelPart::Align].lock == Lock::Before,
               "... but never over a new reconstruction");
        j.lidar.clouds.pop_back();
        j.lidar.in_frame = true;
        expect(plan(j)[ModelPart::Align].act == Act::Redo,
               "... or for a model said to be in the scans' frame already");
        j.lidar.in_frame = false;
        PlanRequest redo;
        redo.redo_model = true;
        p = plan(j, redo);
        expect(p[ModelPart::Align].act == Act::Redo && p[ModelPart::Align].why == Why::Model,
               "a new reconstruction is aligned again");
    }
    build(ws, made);
    {
        SfmJob j = made;
        expect(plan(j)[Step::Dense].act == Act::None, "old settings keep dense processing disabled");
        j.dense.enable = true;
        expect(plan(j)[Step::Dense].act == Act::Run, "enabling dense starts its own step");
        write_cloud(ws / "dense" / "roma.ply");
        expect(spirula::dense::is_dense_seed(ws.string(), (ws / "dense" / "roma.ply").string()) &&
               spirula::dense::is_dense_seed(ws.string(), "dense/roma.ply") &&
               !spirula::dense::is_dense_seed(ws.string(), "other.ply"), "dense seed mask mode recognizes absolute and dataset-relative paths");
        const auto source = ws / "input-to-watch.txt";
        touch(source);
        const std::vector<std::string> watched{source.string()};
        auto write_manifest = [&](int revision = spirula::dense::reconstruction_revision) {
            JsonWriter manifest; manifest.object().field("complete", true);
            manifest.field("reconstruction_revision",revision);
            manifest.field("cloud_bytes", 1).field("input_stamp", spirula::dense::input_stamp(watched));
            manifest.field("input_content_stamp",spirula::dense::input_content_stamp(watched));
            manifest.key("input_paths").array().value(source.generic_string()).end();
            manifest.key("statistics").object().field("exported", 1).end().end();
            std::ofstream(ws / "dense" / "manifest.json") << manifest.str();
        };
        write_manifest();
        StepRecorder rec(ws.string(), read_dataset_record(ws.string()));
        rec.begin(Step::Dense, dense_fields(j.dense), {"roma.ply"}); rec.finish(Step::Dense);
        expect(plan(j)[Step::Dense].act == Act::Reuse, "completed dense settings are reused");
        {
            auto legacy = j;
            legacy.dense.config.pairs.reference_coverage = 0;
            StepRecorder old(ws.string(), read_dataset_record(ws.string()));
            old.begin(Step::Dense, dense_fields(legacy.dense), {"roma.ply"}); old.finish(Step::Dense);
            expect(plan(legacy)[Step::Dense].act == Act::Reuse, "a record from before reference coverage stays fresh at coverage 0");
            legacy.dense.config.pairs.reference_coverage = 2;
            expect(plan(legacy)[Step::Dense].act == Act::Redo, "a reference coverage change invalidates dense output");
            StepRecorder again(ws.string(), read_dataset_record(ws.string()));
            again.begin(Step::Dense, dense_fields(j.dense), {"roma.ply"}); again.finish(Step::Dense);
        }
        {
            // Balanced's pairing before neighbours and references measured the surface.
            auto before = j;
            before.dense.config.apply_preset("balanced");
            before.dense.config.pairs.neighbors = 6; before.dense.config.pairs.reference_coverage = 3;
            auto now = j;
            now.dense.config.apply_preset("balanced");
            StepRecorder old(ws.string(), read_dataset_record(ws.string()));
            old.begin(Step::Dense, dense_fields(before.dense), {"roma.ply"}); old.finish(Step::Dense);
            expect(plan(now)[Step::Dense].act == Act::Reuse, "a cloud from a preset's old pairing is not reused under that preset");
            now.dense.config.pairs.neighbors = 4;
            expect(plan(now)[Step::Dense].act == Act::Redo, "a neighbour change after migration did not invalidate dense output");
            StepRecorder again(ws.string(), read_dataset_record(ws.string()));
            again.begin(Step::Dense, dense_fields(j.dense), {"roma.ply"}); again.finish(Step::Dense);
        }
        auto verified = plan(j); verify_dense_reuse(verified, ws.string());
        expect(verified[Step::Dense].act == Act::Reuse,"dense reuse checks source stamps, not output hashes");
        { std::ofstream edited(ws / "dense" / "roma.ply", std::ios::app); edited << "external edit"; }
        verified = plan(j); verify_dense_reuse(verified, ws.string());
        expect(verified[Step::Dense].act == Act::Reuse,"external cloud edits with stale byte counts remain reusable");
        write_manifest(spirula::dense::reconstruction_revision - 1);
        expect(spirula::dense::artifact_complete(ws.string()) && plan(j)[Step::Dense].act == Act::Run,
               "an older reconstruction remains loadable but is regenerated by processing");
        write_manifest();
        const auto original_time = fs::last_write_time(source);
        verified = plan(j);
        { std::ofstream changed(source,std::ios::binary | std::ios::trunc); changed << "y"; }
        fs::last_write_time(source,original_time + std::chrono::seconds(1));
        verify_dense_reuse(verified, ws.string());
        expect(verified[Step::Dense].act == Act::Redo,"a source edited after planning rejects dense reuse");
        write_manifest();
        j.dense.config.matching_space = "source";
        expect(plan(j)[Step::Dense].act == Act::Redo, "source image matching invalidates dense output");
        j.dense.config.matching_space = "rectified";
        j.dense.config.source_reprojection_error = 0.04;
        expect(plan(j)[Step::Dense].act == Act::Redo, "source pixel tolerance participates in saved settings");
        j.dense.config.source_reprojection_error = spirula::dense::DenseConfig{}.source_reprojection_error;
        j.dense.config.use_masks = false;
        expect(plan(j)[Step::Dense].act == Act::Redo, "mask toggle invalidates the dense artifact");
        j.dense.config.use_masks = true;
        j.dense.config.match.precision = spirula::roma::InferencePrecision::Float32;
        expect(plan(j)[Step::Dense].act == Act::Redo, "precision changes invalidate the dense artifact");
        j.dense.config.match.precision = spirula::roma::InferencePrecision::Automatic;
        j.dense.config.sparse_face_pairs = false;
        expect(plan(j)[Step::Dense].act == Act::Redo, "face selection changes invalidate the dense artifact");
        j.dense.config.sparse_face_pairs = true;
        std::ofstream(source, std::ios::app) << "changed";
        expect(plan(j)[Step::Dense].act == Act::Run, "external input changes invalidate the dense artifact");
        write_manifest();
        std::ofstream(ws / "dense" / "roma.ply", std::ios::app) << "truncated replacement";
        expect(plan(j)[Step::Dense].act == Act::Reuse, "a changed output size does not discard external cloud edits");
        write_cloud(ws / "dense" / "roma.ply");
        j.dense.use_for_training = false;
        j.dense.config.image_cache_bytes = 123456789;
        expect(plan(j)[Step::Dense].act == Act::Reuse, "training selection and cache budget do not invalidate dense output");
        j.dense.config.min_overlap = 0.7;
        const auto changed = plan(j);
        expect(changed[Step::Dense].act == Act::Redo && changed[Step::Model].act == Act::Reuse,
               "dense filtering changes do not rerun SfM");
        PlanRequest redo; redo.redo_model = true;
        expect(plan(j, redo)[Step::Dense].why == Why::Model, "reconstruction changes invalidate dense output");
        redo = {}; redo.redo_dense = true;
        expect(plan(j, redo)[Step::Dense].why == Why::Requested && plan(j, redo)[Step::Model].act == Act::Reuse,
               "dense-only redo leaves the camera reconstruction reusable");
        j.dense.enable = false;
        expect(plan(j)[Step::Dense].act == Act::None, "disabling dense keeps its artifact without running it");
    }

    // ---- a rebuild cut short: only the stages it finished are the record's ------
    build(ws, made);
    {
        touch(ws / "features" / "cam0" / "00010.jpg.bin");
        touch(ws / "matches.bin");
        touch(ws / sfm::resume::kDir / sfm::resume::kExtractSig);
        touch(ws / sfm::resume::kDir / sfm::resume::kMatchSig);
        SfmJob j = made;
        j.pairs = kPairsExhaustive;
        StepRecorder rec(ws.string(), read_dataset_record(ws.string()));
        rec.begin(Step::Model, model_fields(j));
        DatasetPlan p = plan(j);
        expect(p[Step::Model].act == Act::Run && p[Step::Model].why == Why::Resume &&
                   p[ModelPart::Features].act == Act::Run &&
                   p[ModelPart::Matching].act == Act::Redo,
               "cut short before a stage finished, nothing on disk is the new settings'");
        rec.note(Step::Model, kMadeFeatures);
        p = plan(j);
        expect(p[ModelPart::Features].act == Act::Reuse &&
                   p[ModelPart::Matching].act == Act::Run &&
                   p[ModelPart::Matching].why == Why::Resume && !p.ask(),
               "cut short while matching: the matches on disk are the last run's, "
               "so matching is finished rather than reused");
        PlanRequest keep;
        keep.parts[(int)ModelPart::Matching] = PartChoice::Keep;
        expect(plan(j, keep)[ModelPart::Matching].act == Act::Keep,
               "... unless the user keeps them");
        rec.note(Step::Model, kMadeMatches);
        p = plan(j);
        expect(p[ModelPart::Features].act == Act::Reuse &&
                   p[ModelPart::Matching].act == Act::Reuse &&
                   p[ModelPart::Mapping].act == Act::Run,
               "cut short while mapping: both are the new settings' and only mapping is left");
    }

    // ---- depth and normals ---------------------------------------------------
    build(ws, made);
    {
        SfmJob j = made;
        j.geometry.enable = true;
        j.geometry.want_normal = true;
        j.geometry.want_depth = false;
        j.geometry.weights_revision = "original";
        fs::create_directories(ws / "normals");
        touch(ws / "normals" / "cam0" / "00010.png");
        StepRecorder rec(ws.string(), read_dataset_record(ws.string()));
        rec.begin(Step::Geometry, geometry_fields(j.geometry), {"normal"});
        rec.finish(Step::Geometry);
        expect(plan(j)[Step::Geometry].act == Act::Reuse, "maps that are there are reused");
        j.geometry.weights_revision = "replacement";
        expect(plan(j)[Step::Geometry].act == Act::Redo, "replacing weights redoes the maps");
        j.geometry.weights_revision = "original";
        j.geometry.want_depth = true;
        const DatasetPlan add = plan(j);
        expect(add[Step::Geometry].act == Act::Run && add[Step::Geometry].adds &&
                   add[Step::Geometry].kinds == std::vector<std::string>{"depth"},
               "asking for depth too only adds depth");
        expect(geometry_made(add[Step::Geometry], read_dataset_record(ws.string())).size() == 2,
               "... and the record then holds both");
        j.geometry.max_size = 512;
        expect(plan(j)[Step::Geometry].act == Act::Redo, "a new size redoes them");
        j.geometry.max_size = made.geometry.max_size;
        j.quality = 3;
        PlanRequest redo;
        redo.redo_model = true;
        const DatasetPlan p = plan(j, redo);
        expect(p[Step::Geometry].act == Act::Redo && p[Step::Geometry].why == Why::Model,
               "a rebuilt reconstruction redoes them");
    }

    // ---- no record, and the stamp a workspace from before the record left -----
    {
        fs::remove(ws / kDatasetRecordFile);
        SfmJob j = made;
        j.quality = 3;
        DatasetPlan p = plan(j);
        expect(p[Step::Frames].act == Act::Redo &&
                   p[Step::Frames].why == Why::Unrecorded &&
                   p[Step::Model].act == Act::Redo && p.ask(),
               "unrecorded video frames need known timing before their model is reused");
        std::ofstream(ws / ".spirula-frames")
            << "builtin\n--fps\n2\n--adaptive\n0\n--range\n4\n--sharp\n3\n--sync\n1\n"
               "--max-frames\n100000\n--rotate\n1\n--photos\n0\n--360\n0\n--360-size\n0\n"
               "--360-orient\n0,0,0\n--input\n/captures/walk.insv\n\n0\n";
        p = plan(made);
        expect(p[Step::Frames].act == Act::Redo && p.ask(),
               "a legacy stamp cannot recover missing frame timing");
        j = made;
        j.prep.video_fps = 4.0f;
        p = plan(j);
        expect(p[Step::Frames].act == Act::Redo && p.ask(),
               "... and still notices a new rate");
    }

    // ---- a row's switches, back from the record ------------------------------
    {
        const fs::path w = ws.string() + "_order";
        build(w, video_job(w));
        SfmJob back = video_job(w);
        back.prep.inputs[0].use_imu = false;
        restore_record_inputs(read_dataset_record(w.string()), back.prep, back.camera_model);
        expect(!back.prep.inputs[0].sequential && back.prep.inputs[0].use_imu,
               "a record made with the switches at their defaults gives them back");

        SfmJob ran = video_job(w);
        ran.prep.inputs[0].sequential = true;
        ran.prep.inputs[0].use_gps = false;
        build(w, ran);
        // As a record from before the switch has the row: every video went in
        // order, and only the model's sequence says so.
        SfmJob unset = ran;
        unset.prep.inputs[0].sequential = false;
        const bool all[kNumSteps] = {true, true, true, true};
        write_record_settings(w.string(), "{}", encode_record_inputs({unset.prep.inputs, {}}), all);
        back = video_job(w);
        restore_record_inputs(read_dataset_record(w.string()), back.prep, back.camera_model);
        expect(back.prep.inputs[0].sequential, "a video that ran in order comes back in order");
        expect(!back.prep.inputs[0].use_gps && back.prep.inputs[0].use_imu,
               "... with its sensor switches as they were");
        SfmJob clipped = video_job(w);
        clipped.prep.inputs[0].clip_start = 3.25;
        clipped.prep.inputs[0].clip_end = 61.5;
        build(w, clipped);
        back = video_job(w);
        restore_record_inputs(read_dataset_record(w.string()), back.prep, back.camera_model);
        expect(back.prep.inputs[0].clip_start == 3.25 && back.prep.inputs[0].clip_end == 61.5,
               "a video's clip comes back from the record");
        expect(plan(back)[Step::Frames].act == Act::Reuse, "... and its frames are reused");
        expect(plan(back)[Step::Model].act == Act::Reuse, "... and its model is reused");
        fs::remove_all(w);
    }

    {
        const fs::path w = ws.string() + "_stencil";
        SfmJob ran = video_job(w);
        ran.prep.inputs.push_back(insv());
        ran.prep.inputs[0].subdir = "first";
        ran.prep.inputs[1].subdir = "second";
        ran.prep.inputs[1].path = "/captures/return.insv";
        auto& first = ran.prep.inputs[0].stencil;
        first.detect_border = true;
        first.shrink = 0.017f;
        app::MaskShape cut;
        cut.kind = app::MaskShape::Kind::Rect;
        cut.remove = true;
        cut.cx = 0.2345678f;
        first.mask.shapes = {cut};
        first.cameras["cam0"] = {};
        auto& other_camera = first.cameras["cam1"];
        other_camera.mask.shapes = {cut, app::MaskShape{}};
        other_camera.detect_border = true;
        ran.prep.inputs[1].stencil.mask.shapes = {app::MaskShape{}};
        ran.prep.inputs[1].stencil.detect_border = true;
        ran.prep.inputs[1].stencil.cameras["cam0"] = {};
        ran.prep.inputs[1].stencil_follow["cam0"].areas = true;
        for (PrepInput& in : ran.prep.inputs) in.stencil_follow["cam1"].share = 1;
        const std::string image = w.generic_string() + "/./cut.png";
        first.mask.image = image;
        build(w, ran);

        const fs::path record_file = w / kDatasetRecordFile;
        JsonValue legacy = json_parse_file(record_file.string());
        legacy.obj.erase(std::remove_if(legacy.obj.begin(), legacy.obj.end(),
            [](const auto& pair) { return pair.first == "masks_snapshot_by_step"; }), legacy.obj.end());
        for (auto& [name, step_inputs] : legacy.obj)
            if (name == "step_inputs")
                step_inputs.obj.erase(std::remove_if(step_inputs.obj.begin(), step_inputs.obj.end(),
                    [](const auto& pair) { return pair.first == "masks"; }), step_inputs.obj.end());
        JsonWriter writer;
        json_write(writer, legacy);
        std::ofstream(record_file) << writer.str();

        SfmJob back = ran;
        for (PrepInput& in : back.prep.inputs) {
            in.stencil = {};
            in.stencil_follow.clear();
        }
        restore_record_inputs(read_dataset_record(w.string()), back.prep, back.camera_model);
        expect(back.prep.inputs[0].stencil.mask.image == image,
               "the image stencil keeps its recorded path spelling");
        for (PrepInput& in : back.prep.inputs) {
            in.stencil = {};
            in.stencil_follow.clear();
        }
        const bool model_only[kNumSteps] = {false, false, true};
        write_record_settings(w.string(), "{}",
                              encode_record_inputs({back.prep.inputs, {}}, w.string()), model_only);
        restore_record_inputs(read_dataset_record(w.string()), back.prep, back.camera_model);
        const auto& restored = back.prep.inputs[0].stencil;
        expect(restored.detect_border && restored.shrink == 0.017f,
               "the first row's lens border settings come back");
        expect(restored.mask.shapes.size() == 1 && restored.mask.shapes[0].remove &&
                   restored.mask.shapes[0].cx == 0.2345678f,
               "a drawn removal comes back with its original coordinates");
        const auto& cam = restored.for_camera("cam1").mask.shapes;
        expect(cam.size() == 2 && cam[0].remove && !cam[1].remove &&
                   restored.for_camera("cam0").mask.shapes.empty(),
               "each camera's own areas, including an empty override, come back");
        const auto& follows = back.prep.inputs[1].stencil_follow;
        const auto follower = follows.find("cam0");
        expect(follower != follows.end() && follower->second.areas &&
                   back.prep.inputs[1].stencil.for_camera("cam0").mask.shapes.empty(),
               "the camera's choice to follow the same camera in the row above is restored");
        const auto& second = back.prep.inputs[1].stencil.mask.shapes;
        expect(second.size() == 1 && second[0].kind == app::MaskShape::Kind::Ellipse &&
                   !second[0].remove,
               "the second row gets its own drawing back");
        expect(plan(back)[Step::Masks].act == Act::Reuse,
               "a model-only write keeps the legacy Masks snapshot and reuses its masks");
        DatasetRecord mixed = read_dataset_record(w.string());
        mixed.step_inputs[(int)Step::Masks] = json_parse(
            R"({"rows":[{"path":"/captures/walk.insv"},{"path":"/captures/return.insv","stencil":{}}]})");
        restore_record_inputs(mixed, back.prep, back.camera_model);
        expect(back.prep.inputs[0].stencil.detect_border &&
                   back.prep.inputs[0].stencil.mask.shapes.size() == 1 &&
                   back.prep.inputs[1].stencil.empty(),
               "an absent stencil leaves the drawing alone; an explicit empty stencil clears it");
        fs::remove_all(w);
    }

    {
        const fs::path w = ws.string() + "_aborted_masks";
        SfmJob ran = video_job(w);
        ran.prep.inputs[0].stencil.mask.shapes = {app::MaskShape{}};
        ran.prep.mask_clicks.emplace_back().x = 0.25f;
        build(w, ran, R"({"mask_border":true})");

        SfmJob redo = video_job(w);
        const bool masks_only[kNumSteps] = {false, true};
        const std::string settings = R"({"mask_border":false})";
        const auto draft = encode_record_inputs({redo.prep.inputs, {}}, w.string());
        write_record_settings(w.string(), settings, draft, masks_only);
        auto still_uses_old_drawing = [&] {
            SfmJob back = video_job(w);
            const DatasetRecord saved = read_dataset_record(w.string());
            restore_record_inputs(saved, back.prep, back.camera_model);
            const JsonValue* border = saved.settings.find("mask_border");
            const bool old_drawing = back.prep.inputs[0].stencil.mask.shapes.size() == 1 &&
                back.prep.mask_clicks.size() == 1 && back.prep.mask_clicks[0].x == 0.25f &&
                border && border->as_bool();
            return std::make_pair(old_drawing, plan(back)[Step::Masks].act);
        };
        expect(still_uses_old_drawing() == std::make_pair(true, Act::Reuse),
               "a lock-failed redo keeps the old drawing, clicks and masks");

        StepRecorder record(w.string(), read_dataset_record(w.string()), {settings, draft});
        redo.prep.mask_clicks.emplace_back().x = 0.75f;
        apply_masks_plan(plan(redo)[Step::Masks], redo.prep);
        record.begin_masks(redo.prep);
        auto resumes_new_drawing = [&] {
            SfmJob back = video_job(w);
            const DatasetRecord saved = read_dataset_record(w.string());
            restore_record_inputs(saved, back.prep, back.camera_model);
            const JsonValue* border = saved.settings.find("mask_border");
            const StepPlan masks = plan(back)[Step::Masks];
            return back.prep.inputs[0].stencil.mask.shapes.empty() &&
                   back.prep.mask_clicks.size() == 1 && back.prep.mask_clicks[0].x == 0.75f &&
                   border && !border->as_bool() && masks.act == Act::Redo &&
                   masks.why == Why::Resume;
        };
        expect(resumes_new_drawing(),
               "an interrupted redo restores its drawing, clicks and settings and redoes them all");
        write_record_settings(w.string(), settings, draft, masks_only);
        expect(resumes_new_drawing(), "launching again after interruption keeps that drawing");
        record.finish(Step::Masks);
        SfmJob back = ran;
        const DatasetRecord finished = read_dataset_record(w.string());
        restore_record_inputs(finished, back.prep, back.camera_model);
        const JsonValue* border = finished.settings.find("mask_border");
        expect(back.prep.inputs[0].stencil.mask.shapes.empty() &&
                   back.prep.mask_clicks.size() == 1 && back.prep.mask_clicks[0].x == 0.75f &&
                   border && !border->as_bool(),
               "finishing masks records the new drawing, live click and preset option");
        fs::remove_all(w);
    }

    {
        const fs::path w = ws.string() + "_disabled_stencil";
        SfmJob panel = video_job(w);
        panel.prep.inputs[0].stencil.mask.shapes = {app::MaskShape{}};
        SfmJob run = panel;
        run.prep.inputs[0].stencil = {};
        build(w, run, R"({"mask_border":false})", &panel.prep.inputs);
        SfmJob back = video_job(w);
        const DatasetRecord saved = read_dataset_record(w.string());
        restore_record_inputs(saved, back.prep, back.camera_model);
        expect(back.prep.inputs[0].stencil.mask.shapes.size() == 1,
               "segmentation with fixed areas disabled preserves the editable drawing");
        SfmJob disabled = back;
        const JsonValue* enable = saved.settings.find("mask_border");
        disabled.prep.inputs[0].stencil = {};
        expect(enable && !enable->as_bool() && plan(disabled)[Step::Masks].act == Act::Reuse &&
                   plan(back)[Step::Masks].act == Act::Redo,
               "disabled drawing reuses the masks until fixed areas are re-enabled");
        fs::remove_all(w);
    }

    {
        const fs::path w = ws.string() + "_hemisphere";
        SfmJob panel = video_job(w);
        panel.prep.pano.mode = app::Pano360Mode::Equirect;
        auto& row = panel.prep.inputs[0];
        row.path = "/captures/walk.360";
        row.active_lens = 0;
        row.pano360_fit.found.face = 128;
        row.pano360 = input_layout(panel.prep.pano, row);
        SfmJob ran = panel;
        apply_lens_borders(ran.prep.inputs, ran.prep.pano);
        expect(ran.prep.inputs[0].stencil.mask.border.has_value(),
               "one-lens equirectangular masks use a generated hemisphere");
        build(w, ran);
        SfmJob back = panel;
        auto& reopened = back.prep.inputs[0];
        reopened.active_lens = -1;
        reopened.pano360 = input_layout(back.prep.pano, reopened);
        restore_record_inputs(read_dataset_record(w.string()), back.prep, back.camera_model);
        expect(reopened.active_lens == 0 && reopened.pano360.lenses == 1 &&
                   !reopened.stencil.mask.border,
               "reopen restores the lens choice but not the generated hemisphere");
        SfmJob resumed = back;
        apply_lens_borders(resumed.prep.inputs, resumed.prep.pano);
        expect(plan(resumed)[Step::Masks].act == Act::Reuse,
               "re-deriving the hemisphere for the restored lens choice reuses its masks");
        reopened.active_lens = -1;
        reopened.pano360 = input_layout(back.prep.pano, reopened);
        apply_lens_borders(back.prep.inputs, back.prep.pano);
        expect(reopened.pano360.lenses == 3 && !reopened.stencil.mask.border &&
                   plan(back)[Step::Masks].act == Act::Redo,
               "switching back to both lenses rebuilds masks without a residual hemisphere");
        fs::remove_all(w);
    }

    {
        const fs::path w = ws.string() + "_first_clicks";
        fs::remove_all(w);
        SfmJob launch = video_job(w);
        launch.prep.mask_prompt.clear();
        launch.prep.mask_feature_prompt.clear();
        launch.prep.mask_clicks.emplace_back().x = 0.375f;
        launch.prep.inputs[0].stencil.mask.shapes = {app::MaskShape{}};
        const bool all[kNumSteps] = {true, true, true};
        const auto draft =
            encode_record_inputs({launch.prep.inputs, launch.prep.mask_clicks}, w.string());
        write_record_settings(w.string(), "{}", draft, all);
        auto restores_draft = [&] {
            SfmJob back = video_job(w);
            back.prep.mask_prompt.clear();
            back.prep.mask_feature_prompt.clear();
            restore_record_inputs(read_dataset_record(w.string()), back.prep, back.camera_model);
            return back.prep.inputs[0].stencil.mask.shapes.size() == 1 &&
                   back.prep.mask_clicks.size() == 1 && back.prep.mask_clicks[0].x == 0.375f &&
                   plan(back)[Step::Masks].act == Act::Run;
        };
        expect(restores_draft(), "cancelling the first run before Masks restores its drawing and clicks");
        StepRecorder recorder(w.string(), read_dataset_record(w.string()), {"{}", draft});
        recorder.begin(Step::Frames, frames_fields(launch.prep));
        recorder.finish(Step::Frames, {{"", launch.prep.inputs[0].path, 0.0, true}});
        touch(w / "images" / "cam0" / "00010.jpg");
        recorder.begin_masks(launch.prep);
        touch(w / "masks" / "cam0" / "00010.jpg.png");
        expect(restores_draft(), "cancelling the first run during Masks restores its drawing and clicks");
        fs::remove_all(w);
    }

    {
        const fs::path w = ws.string() + "_review_clicks";
        fs::remove_all(w);
        SfmJob launch = video_job(w);
        launch.prep.mask_clicks.emplace_back().x = 0.375f;
        launch.prep.inputs[0].stencil.mask.shapes = {app::MaskShape{}};
        const bool all[kNumSteps] = {true, true, true};
        const auto draft =
            encode_record_inputs({launch.prep.inputs, launch.prep.mask_clicks}, w.string());
        const std::string settings = R"({"mask_border":true,"blur_review":false,"geometry_enable":false})";
        write_record_settings(w.string(), settings, draft, all);
        StepRecorder recorder(w.string(), read_dataset_record(w.string()), {settings, draft});
        SfmJob reviewed = video_job(w);
        reviewed.prep.inputs[0].fps = 3.0f;
        const bool frames_only[kNumSteps] = {true};
        write_record_settings(w.string(),
                              R"({"mask_border":false,"blur_review":true,"geometry_enable":true})",
                              encode_record_inputs({reviewed.prep.inputs, {}}, w.string()),
                              frames_only, RecordSettingsSource::FrameReview);
        recorder.begin(Step::Frames, frames_fields(reviewed.prep));
        recorder.finish(Step::Frames, {{"", launch.prep.inputs[0].path, 0.0, true}});
        touch(w / "images" / "cam0" / "00010.jpg");
        recorder.begin_masks(launch.prep);
        SfmJob back = video_job(w);
        const DatasetRecord saved = read_dataset_record(w.string());
        restore_record_inputs(saved, back.prep, back.camera_model);
        const JsonValue* border = saved.settings.find("mask_border");
        const JsonValue* review = saved.settings.find("blur_review");
        const JsonValue* geometry = saved.settings.find("geometry_enable");
        expect(geometry && geometry->as_bool(), "enabling Geometry during frame review survives reopening");
        const DatasetPlan restored = plan(back);
        expect(back.prep.inputs[0].fps == 3.0f && restored[Step::Frames].act == Act::Reuse &&
                   review && review->as_bool() &&
                   back.prep.inputs[0].stencil.mask.shapes.size() == 1 &&
                   back.prep.mask_clicks.size() == 1 && back.prep.mask_clicks[0].x == 0.375f &&
                   border && border->as_bool() && restored[Step::Masks].act == Act::Run,
               "frame review updates its frame settings without replacing the first Masks draft");
        fs::remove_all(w);
    }

    for (bool started : {false, true}) {
        const fs::path w = ws.string() + "_legacy_mask_draft";
        fs::remove_all(w);
        fs::create_directories(w);
        std::ofstream(w / kDatasetRecordFile) << '{'
            << (started ? R"("steps":{"masks":{"complete":false}},)" : "")
            << R"("step_settings":{"masks":{"mask_border":false}},"step_inputs":{"masks":{
                "rows":[{"path":"/captures/walk.insv"}],"clicks":[{"x":0.125}]}}})";
        SfmJob launch = video_job(w);
        launch.prep.mask_clicks.emplace_back().x = 0.625f;
        launch.prep.inputs[0].stencil.mask.shapes = {app::MaskShape{}};
        const bool all[kNumSteps] = {true, true, true};
        const auto draft =
            encode_record_inputs({launch.prep.inputs, launch.prep.mask_clicks}, w.string());
        write_record_settings(w.string(), R"({"mask_border":true})", draft, all);
        SfmJob back = video_job(w);
        const DatasetRecord saved = read_dataset_record(w.string());
        restore_record_inputs(saved, back.prep, back.camera_model);
        const JsonValue* border = saved.settings.find("mask_border");
        expect(back.prep.inputs[0].stencil.mask.shapes.size() == 1 &&
                   back.prep.mask_clicks.size() == 1 && back.prep.mask_clicks[0].x == 0.625f &&
                   border && border->as_bool() && plan(back)[Step::Masks].act == Act::Run,
               started ? "new launch replaces the draft from an interrupted older version"
                       : "new launch replaces the draft from an unstarted older version");
        fs::remove_all(w);
    }

    {
        // A scan's drawn areas: the plan before the run has no input for its
        // photographs yet, the run has; both must record the same.
        PrepJob before = video_job(ws).prep;
        before.scan_stencils["/scans/hall.e57"].mask.shapes.resize(1);
        PrepJob during = before;
        PrepInput photos;
        photos.path = (ws / "lidar" / "photos" / "scan_hall").string();
        photos.subdir = "scan_hall";
        photos.scan = "/scans/hall.e57";
        photos.stencil = before.scan_stencils.begin()->second;
        during.inputs.push_back(photos);
        expect(masks_fields(before) == masks_fields(during),
               "a scan's drawn areas are recorded under the scan, before and during the run");
        PrepJob changed = before;
        changed.scan_stencils.begin()->second.mask.shapes.resize(2);
        expect(!(masks_fields(changed) == masks_fields(before)),
               "... and drawing on them again is a masks setting changed");

        SfmJob plain = video_job(ws), scanned = video_job(ws);
        scanned.lidar.clouds = scanned.lidar.with_photos = {"/scans/hall.e57"};
        SfmJob running = scanned;
        photos.camera_model = "equirectangular";
        photos.sequential = true;
        running.prep.inputs.push_back(photos);
        expect(model_fields(scanned) == model_fields(running),
               "the model records a scan's photographs by scan, before and during the run");
        expect(!(model_fields(plain) == model_fields(scanned)),
               "... and a scan's photographs joining is a model change");
    }

    {
        // Two clips' lenses fitting one circle: who shares is a masks setting.
        PrepJob own = video_job(ws).prep;
        own.inputs.push_back(own.inputs[0]);
        own.inputs[0].subdir = "a";
        own.inputs[1].subdir = "b";
        for (PrepInput& in : own.inputs) in.stencil.detect_border = true;
        PrepJob shared = own;
        for (PrepInput& in : shared.inputs) in.stencil_follow[""].share = 1;
        expect(!(masks_fields(shared) == masks_fields(own)),
               "lenses sharing their border circle is a masks setting changed");
        PrepJob renumbered = shared;
        for (PrepInput& in : renumbered.inputs) in.stencil_follow[""].share = 7;
        expect(masks_fields(renumbered) == masks_fields(shared),
               "... recorded by who shares, not by the share's number");
    }

    // ---- and what the old stamps still say, back on the panel --------------
    {
        std::ofstream(ws / ".spirula-recon")
            << "builtin\n--quality\nextreme\n--data-type\nvideo\n--camera-model\n"
               "thin-prism-fisheye\n--camera-mode\nfolder\n--mapper\nflat\n--features\n"
               "sift\n--matcher\nbruteforce\n--no-prefilter-sequential\n--manifest\n"
               "image_dir: /x/images\\nrigs:\\n- name: rig\\n  kind: dual-fisheye\\n"
               "  members:\\n  - prefix: cam0\\n  - prefix: cam1\\nsequences:\\n"
               "- members:\\n  - cam0\\n  - cam1\\n\n--metric-gps\nhorizontal\n--masks\n"
               "/x/masks\n";
        SfmJob j;
        bool colmap = true;
        const DatasetRecord old = read_legacy_settings(ws.string(), j, colmap);
        expect(old.present && !colmap && j.quality == 3 && sfm_pairs(j.pairs) == kPairsPrefilter &&
                   j.camera_model == "thin-prism-fisheye" && j.metric_gps == 1 &&
                   j.mask_features && j.prep.video_fps == 2.0f,
               "the old stamps give back the settings they recorded");
        SfmJob d = dropped_images(ws, made);
        restore_record_inputs(old, d.prep, d.camera_model);
        const PrepInput& in = d.prep.inputs[0];
        expect(in.sequential && in.subcameras[0].rig == kRigOwn &&
                   in.subcameras[1].rig_dual_fisheye,
               "... and the camera folders their rig and order");
    }

    // ---- the video behind the frames, for a run that keeps them ---------------
    {
        build(ws, made);
        std::vector<PrepCapture> c = recorded_captures(ws.string(), made.prep);
        // Absolute as the record keeps it: Windows puts the current drive in front.
        const std::string walk = fs::absolute("/captures/walk.insv").lexically_normal().generic_string();
        expect(c.size() == 1 && c[0].path == walk && c[0].subdir.empty() &&
                   c[0].source_indices(),
               "source-indexed extraction retains exact frame timing");
        SfmJob f = made;
        f.prep.force_external_decode = true;
        StepRecorder r(ws.string(), read_dataset_record(ws.string()));
        r.begin(Step::Frames, frames_fields(f.prep));
        r.finish(Step::Frames, {{"", walk, 6.0, false}});
        c = recorded_captures(ws.string(), made.prep);
        expect(c.size() == 1 && c[0].fps == 6.0,
               "legacy resampled timing survives a different decoder choice");
        const fs::path video = fs::temp_directory_path() / "spirula_dataset_plan_test.insv";
        touch(video);
        r.begin(Step::Frames, frames_fields(made.prep));
        r.finish(Step::Frames, {{"", video.string(), 7.5, true}});
        c = recorded_captures(ws.string(), made.prep);
        expect(c.size() == 1 && c[0].fps == 7.5 && c[0].lockstep,
               "what the extraction recorded wins over the fields");
        PrepCapture offset{"", video.string(), 6.0, false};
        offset.time_offset = 12.5;
        r.begin(Step::Frames, frames_fields(made.prep));
        r.finish(Step::Frames, {offset});
        c = recorded_captures(ws.string(), made.prep);
        expect(c.size() == 1 && c[0].time_offset == 12.5,
               "a clip's start, where ffmpeg numbered from, is kept with the frames");
        offset.fps = 0.0;
        r.begin(Step::Frames, frames_fields(made.prep));
        r.finish(Step::Frames, {offset});
        c = recorded_captures(ws.string(), made.prep);
        expect(c.size() == 1 && c[0].fps == 0.0 && !c[0].source_indices() &&
                   c[0].time_offset == 12.5,
               "a full-rate legacy clip cannot treat clip-relative stems as source click frames");
        SfmJob d = dropped_images(ws, made);
        c = captures_behind(d.prep);
        expect(c.size() == 1 && c[0].path == video.string() && c[0].subdir.empty(),
               "the dataset's images/ dropped back in keeps its video");
        d.prep.inputs[0].subdir = "walk";
        c = captures_behind(d.prep);
        expect(c.size() == 1 && c[0].subdir == "walk", "... under the folder it is gathered into");
        fs::remove(video);
        expect(captures_behind(d.prep).empty(), "... while the video is still there");
    }

    // ---- how each video's frames are chosen: "^" chains down the list --------
    {
        PrepJob j;
        for (const char* name : {"a", "b", "c", "d"}) {
            PrepInput in;
            in.path = std::string("/captures/") + name + ".mp4";
            in.subdir = name;
            in.is_video = true;
            in.video_tracks = 1;
            in.camera_model = "opencv";
            j.inputs.push_back(in);
        }
        const PrepJob plain = j;
        auto at = [&](size_t i) { return video_sampling(j.inputs, j, i); };
        auto groups = [&] {
            std::vector<size_t> g;
            for (size_t i = 0; i < j.inputs.size(); i++) g.push_back(motion_group(j.inputs, j, i));
            return g;
        };
        // Only the fields that say how frames are chosen, as "scope key=value".
        auto chosen = [](const PrepJob& job) {
            std::set<std::string> out;
            for (const StepField& f : frames_fields(job))
                if (f.key == "fps" || f.key == "own_motion_budget" || f.key == "motion_group" ||
                    f.key.rfind("adaptive", 0) == 0 || f.key == "track_camera" || f.key == "track_overlap")
                    out.insert(f.scope + " " + f.key + "=" + f.value);
            return out;
        };
        using Fields = std::set<std::string>;
        using Groups = std::vector<size_t>;

        j.inputs[1].fps = 6.0f;
        expect(at(0).fps == 2.0f && at(1).fps == 6.0f && at(3).fps == 6.0f,
               "the rows below follow a row that states a rate");
        j.inputs[2].fps = kFpsEveryFrame;
        expect(every_frame(j, j.inputs[3]) && !every_frame(j, j.inputs[1]), "every frame is a rate");

        j = plain;
        j.inputs[1].track = 1;
        j.inputs[1].fps = 9.0f;
        j.inputs[1].motion = kMotionOwn;
        j.inputs[2].track = -1;
        j.inputs[2].track_overlap = 0.6f;
        j.inputs[3].track = 1;
        expect(at(1).track && at(1).rate() == kTrackFallbackFps && !at(2).track && at(2).fps == 2.0f &&
                   at(2).motion == kMotionOff && at(3).overlap == 0.8f && tracks_any(j.inputs, j),
               "a row's mode is its own, and what its mode does not use reaches no other row");
        expect(chosen(j) == Fields{"a fps=2", "a track_camera=off", "c fps=2", "c track_camera=off",
                                   " track_camera=on", " track_overlap=0.8", " adaptive_fps=off"},
               "a mixed list records each video's own way");
        j.inputs[3].track_overlap = 0.7f;
        expect(chosen(j).count("d track_overlap=0.7") == 1, "... and an overlap unlike the first");

        // Motion groups, of videos at different rates and apart in the list too.
        j = plain;
        j.adaptive_fps = true;
        expect(groups() == Groups{0, 0, 0, 0} &&
                   chosen(j) == Fields{"a fps=2", "b fps=2", "c fps=2", "d fps=2", " adaptive_fps=on",
                                       " adaptive_range=4"},
               "following videos share one budget, recorded as it always was");
        j.inputs[1].fps = 4.0f;
        expect(groups() == Groups{0, 0, 0, 0} && chosen(j).count("b motion_group=a") == 1,
               "another rate stays in the group, which the record says");
        j.inputs[1].motion = kMotionOwn;
        j.inputs[2].motion = kMotionFirstShared;
        expect(groups() == Groups{0, 1, 0, 0} && chosen(j).count("c motion_group=a") == 1,
               "a group reaches past a video on its own");
        j.inputs[0].is_bag = true;
        expect(groups() == Groups{0, 1, 2, 2}, "a bag keeps out of every group");
        j.inputs[0].is_bag = false;
        j.inputs[3].motion = kMotionOff;
        expect(groups() == Groups{0, 1, 0, 3} && !at(3).adaptive() &&
                   chosen(j).count("d adaptive_fps=off") == 1,
               "a video can be left at a steady rate");

        // Edits that keep what the other rows resolve to.
        j = plain;
        j.track_camera = true;
        j.inputs[2].track = -1;
        j.inputs[2].fps = 5.0f;
        std::vector<VideoSampling> want;
        for (size_t i = 0; i < 4; i++) want.push_back(at(i));
        want[0].track = false;
        want[0].fps = 3.0f;
        set_video_samplings(j.inputs, j, want);
        expect(!j.track_camera && j.video_fps == 3.0f && at(1).track && at(2).fps == 5.0f &&
                   !at(3).track && at(3).fps == 5.0f && j.inputs[3].track == 0,
               "one row's edit leaves the others as they resolved, following where they can");

        // The first row leaves; the next becomes the job's.
        j = plain;
        j.inputs[1].track = 1;
        j.inputs[1].track_overlap = 0.6f;
        j.inputs[1].fps = 9.0f;
        j.inputs[2].track = -1;
        j.inputs.erase(j.inputs.begin());
        normalize_video_sampling(j.inputs, j);
        expect(j.track_camera && j.track_overlap == 0.6f && j.video_fps == 2.0f &&
                   j.inputs[0].track == 0 && !at(1).track && at(1).fps == 2.0f,
               "the new first row's choices become the job's, less the hidden ones");
    }

    // ---- records from before a video could say how its frames are chosen -----
    {
        const fs::path w = ws.string() + "_sampling";
        SfmJob j = video_job(w);
        for (const char* name : {"a", "b", "c"}) {
            PrepInput in = insv();
            in.path = std::string("/captures/") + name + ".insv";
            in.subdir = name;
            j.prep.inputs.push_back(in);
        }
        j.prep.inputs.erase(j.prep.inputs.begin());
        // Rewrites the record as it was: no such keys on the rows, and `add` to the fields.
        auto age = [&](const std::vector<std::array<std::string, 3>>& add,
                       const std::set<std::string>& drop) {
            const fs::path file = w / kDatasetRecordFile;
            std::stringstream text;
            text << std::ifstream(file, std::ios::binary).rdbuf();
            JsonValue root = json_parse(text.str());
            std::function<void(JsonValue&)> walk = [&](JsonValue& v) {
                v.obj.erase(std::remove_if(v.obj.begin(), v.obj.end(),
                                           [](const auto& kv) { return kv.first == "motion"; }),
                            v.obj.end());
                for (auto& [key, child] : v.obj) {
                    if (key == "fields" && child.is_array()) {
                        auto& rows = child.arr;
                        const bool frames = std::any_of(rows.begin(), rows.end(), [](const JsonValue& f) {
                            return f.arr[0].str == "sharp_window";
                        });
                        if (!frames) continue;
                        rows.erase(std::remove_if(rows.begin(), rows.end(),
                                                  [&](const JsonValue& f) { return drop.count(f.arr[0].str); }),
                                   rows.end());
                        for (const auto& f : add) {
                            JsonValue row;
                            row.type = JsonValue::Type::Array;
                            for (const std::string& part : f) {
                                row.arr.emplace_back();
                                row.arr.back().type = JsonValue::Type::String;
                                row.arr.back().str = part;
                            }
                            rows.push_back(row);
                        }
                    }
                    walk(child);
                }
                for (JsonValue& child : v.arr) walk(child);
            };
            walk(root);
            JsonWriter out;
            json_write(out, root);
            std::ofstream(file, std::ios::binary | std::ios::trunc) << out.str();
        };
        auto reopened = [&](const SfmJob& like) {
            SfmJob back = like;
            for (PrepInput& in : back.prep.inputs) {
                in.fps = 0.0f;
                in.motion = kMotionAbove;
            }
            restore_record_inputs(read_dataset_record(w.string()), back.prep, back.camera_model);
            return back;
        };

        j.prep.adaptive_fps = true;
        j.prep.inputs[1].fps = 2.0f;
        SfmJob was = j;
        was.prep.inputs[1].motion = kMotionFirstShared + 1;
        build(w, was);
        age({}, {});
        SfmJob back = reopened(j);
        expect(motion_group(back.prep.inputs, back.prep, 1) == 1 &&
                   motion_group(back.prep.inputs, back.prep, 2) == 1 &&
                   plan(back)[Step::Frames].act == Act::Reuse,
               "a rate typed in a record from before was a budget of its own, and still is");
        back.prep.inputs[1].motion = kMotionAbove;
        expect(plan(back)[Step::Frames].act == Act::Redo, "... which joining the row above changes");

        SfmJob tracked = j;
        tracked.prep.adaptive_fps = false;
        tracked.prep.track_camera = true;
        build(w, tracked);
        age({{"fps", "a", "5"}, {"fps", "b", "2"}, {"fps", "c", "2"}}, {});
        expect(plan(reopened(tracked))[Step::Frames].act == Act::Reuse,
               "a tracked video's rate, which older records list, changes nothing");
        tracked.prep.video_fps = 0.0f;
        tracked.prep.inputs[1].fps = kFpsEveryFrame;
        build(w, tracked);
        age({{"fps", "a", "0"}, {"fps", "b", "0"}, {"fps", "c", "0"}}, {});
        back = reopened(tracked);
        expect(plan(back)[Step::Frames].act == Act::Reuse &&
                   video_sampling(back.prep, back.prep.inputs[0]).track &&
                   video_sampling(back.prep, back.prep.inputs[1]).track,
               "legacy SLAM still tracks when the default or a row's saved rate is zero");
        std::ofstream(w / ".spirula-frames")
            << "builtin\n--fps\n0\n--track\n1\n--input\n/captures/a.insv\na\n0\n";
        bool colmap = false;
        SfmJob stamped;
        read_legacy_settings(w.string(), stamped, colmap);
        expect(stamped.prep.track_camera && stamped.prep.video_fps == 0.0f,
               "legacy frame stamps preserve SLAM with a zero rate");
        tracked.prep.video_fps = 2.0f;
        tracked.prep.inputs[1].fps = tracked.prep.inputs[2].fps = 2.0f;

        SfmJob mixed = tracked;
        mixed.prep.inputs[1].track = -1;
        expect(plan(mixed)[Step::Frames].act == Act::Redo, "leaving SLAM for a rate makes other frames");
        build(w, mixed);
        expect(plan(mixed)[Step::Frames].act == Act::Reuse, "... and is kept once made");
        mixed.prep.inputs[1].fps = 3.0f;
        expect(plan(mixed)[Step::Frames].act == Act::Redo, "... until its own rate changes");

        const RecordInputs rows = decode_record_inputs(
            json_parse(encode_record_inputs({mixed.prep.inputs, {}}, w.string())), w.string());
        expect(rows.has_motion && rows.rows[1].track == -1 && rows.rows[1].fps == 3.0f,
               "a row's own way of choosing frames is kept with the dataset");
        fs::remove_all(w);
    }

    {
        PrepInput in = insv();
        expect(is_dual_lens(in), "dual-fisheye clip defaults to dual lens");
        expect(lens_dirs(PrepJob{}, in).size() == 2, "dual-fisheye clip has two lens dirs");
        in.active_lens = 1;
        expect(!is_dual_lens(in), "selecting single track is not dual lens");
        expect(lens_dirs(PrepJob{}, in) == std::vector<std::string>{"cam1"},
               "a single track keeps its own lens folder, where its calibration is looked up");
        expect(has_fisheye_lens(in), "single active track retains fisheye lens model");
        in.stencil.cameras["cam0"].mask.shapes.resize(1);
        in.stencil.cameras["cam1"].mask.shapes.resize(2);
        expect(stencil_cameras(PrepJob{}, in) == std::vector<std::string>{"cam1"},
               "the fixed areas list the extracted lens only");
        expect(lens_setup(in).empty(), "one lens of a dual file has no setup to share");
        in.active_lens = -1;
        in.path = "/captures/VID_1.INSV";
        expect(lens_setup(in, 2880, 2880) == ".insv 2880x2880",
               "a dual file's type and frame size name its setup");
        in.path = "/captures/VID_1.osv";
        expect(lens_setup(in, 2880, 2880) != ".insv 2880x2880", "another type is another setup");
        in.path = "/captures/VID_1.insv";
        const LensCamera x5{"Insta360 X5 SN1", 0.80484}, a1{"Antigravity A1 SN2", 0.80484};
        expect(lens_setup(in, 1920, 1920, x5) == lens_setup(in, 2880, 2880, x5),
               "one camera's lens mode at two sizes is one setup");
        expect(lens_setup(in, 3840, 3840, x5) != lens_setup(in, 3840, 3840, a1),
               "two cameras of one frame size are two setups");
        expect(lens_setup(in, 2880, 2880, x5) !=
                   lens_setup(in, 2880, 2880, LensCamera{x5.name, 0.8148}),
               "a mode that crops the sensor is another setup");
        expect(lens_setup(in, 1920, 1920, LensCamera{x5.name, 0}) !=
                   lens_setup(in, 2880, 2880, LensCamera{x5.name, 0}),
               "with no calibration, the frame size tells the modes apart");
        PrepInput phone = insv();
        phone.path = "/captures/phone.mp4";
        expect(lens_setup(phone).empty(), "a phone clip has none");
    }
    {
        PrepInput in = insv();
        in.path = "/captures/walk.prx";
        in.video_tracks = 1;
        in.packed_lenses = 2;
        expect(is_dual_lens(in) && lens_dirs(PrepJob{}, in).size() == 2, "a packed clip is two lenses");
        in.active_lens = 1;
        expect(!is_dual_lens(in), "one lens of a packed clip is not a dual-lens input");
        expect(lens_dirs(PrepJob{}, in) == std::vector<std::string>{"cam1"},
               "one packed lens keeps its own folder");
        expect(kept_track(in) == -1, "a packed lens is cut from the clip's one track");
        PrepInput tracks = insv();
        tracks.active_lens = 1;
        expect(kept_track(tracks) == 1, "a lens with a track of its own is decoded alone");
        PrepInput photos;
        photos.path = "/captures/shots";
        photos.packed_lenses = 2;
        photos.active_lens = 0;
        expect(lens_dirs(PrepJob{}, photos) == std::vector<std::string>{"cam0"},
               "one lens of packed photographs keeps its own folder");
    }
    {
        const fs::path w = ws.string() + "_track";
        SfmJob both = video_job(w), one = video_job(w);
        one.prep.inputs[0].active_lens = 1;
        bool named = false;
        for (const StepField& f : frames_fields(one.prep))
            named = named || (f.key == "active_lens" && f.value == "cam1");
        expect(named && !(frames_fields(both.prep) == frames_fields(one.prep)),
               "the lens extracted is a frames setting of its own");
        build(w, one);
        SfmJob back = video_job(w);
        restore_record_inputs(read_dataset_record(w.string()), back.prep, back.camera_model);
        expect(back.prep.inputs[0].active_lens == 1, "the lens extracted comes back from the record");
        expect(plan(back)[Step::Frames].act == Act::Reuse, "... and its frames are reused");
        const DatasetPlan p = plan(both);
        expect(p[Step::Frames].act == Act::Redo && p[Step::Frames].can_keep,
               "both lenses again is a setting changed, not a source that went stale");
        fs::remove_all(w);
    }

    // ---- moved dataset input rows and missing-absolute fallback --------------
    {
        const fs::path old_parent = ws.string() + "_move_old";
        const fs::path old_ws = old_parent / "dataset";
        const fs::path new_parent = ws.string() + "_move_new";
        const fs::path new_ws = new_parent / "dataset";
        fs::remove_all(old_parent);
        fs::remove_all(new_parent);
        fs::create_directories(old_ws);
        const fs::path old_video = old_parent / "clip.OSV";
        touch(old_video);

        PrepInput row = insv();
        row.path = old_video.string();
        row.focal_factor = 0.75f;
        MaskClick clk;
        clk.x = 12.0f;
        clk.y = 34.0f;
        clk.source = old_video.string();
        const fs::path old_bag = old_parent / "scan.bag";
        touch(old_bag);
        RecordedScans scans;
        scans.in_frame = true;
        RecordedScan scan;
        scan.path = old_bag.string();
        scan.bag = true;
        scan.select.lidar = "/points";
        scan.select.lidar_imu = "none";
        scan.clip_start = 4.5123456789;
        scan.clip_end = 9.2;
        scan.stencil_follow["front"] = {2, true};
        scans.rows.push_back(scan);
        const std::string encoded = encode_record_inputs({{row}, {clk}, &scans}, old_ws.string());
        const JsonValue parsed = json_parse(encoded);
        expect(parsed.find("rows")->arr[0].find("path")->as_string() == "../clip.OSV" &&
                   parsed.find("clicks")->arr[0].find("source")->as_string() == "../clip.OSV",
               "record inputs encode sibling video relative to workspace");

        const bool all[kNumSteps] = {true, true, true, true};
        write_record_settings(old_ws.string(), "{}", encoded, all);
        fs::rename(old_parent, new_parent);
        const fs::path moved_video = new_parent / "clip.OSV";

        const RecordInputs dec =
            decode_record_inputs(read_dataset_record(new_ws.string()).inputs, new_ws.string());
        expect(dec.rows.size() == 1 &&
                   fs::equivalent(fs::u8path(dec.rows[0].path), moved_video) &&
                   dec.clicks.size() == 1 &&
                   fs::equivalent(fs::u8path(dec.clicks[0].source), moved_video),
               "moved record inputs resolve relative path to moved video");
        expect(dec.scans && dec.scans->rows.size() == 1 && dec.scans->in_frame &&
                   fs::equivalent(fs::u8path(dec.scans->rows[0].path), new_parent / "scan.bag") &&
                   dec.scans->rows[0].bag && dec.scans->rows[0].select.lidar == "/points" &&
                   dec.scans->rows[0].select.lidar_imu == "none" &&
                   dec.scans->rows[0].clip_start == scan.clip_start && dec.scans->rows[0].clip_end == 9.2 &&
                   dec.scans->rows[0].stencil_follow.at("front").share == 2,
               "moved scan records keep the topic, clip and scan settings");

        // Legacy absolute path missing after move falls back to sibling filename.
        PrepInput legacy_row = row;
        legacy_row.path = "/missing/dir/clip.OSV";
        MaskClick legacy_clk = clk;
        legacy_clk.source = "/missing/dir/clip.OSV";
        const std::string legacy_inputs = encode_record_inputs({{legacy_row}, {legacy_clk}});
        write_record_settings(new_ws.string(), "{}", legacy_inputs, all);
        StepRecord legacy_masks;
        legacy_masks.complete = true;
        write_step_record(new_ws.string(), Step::Masks, legacy_masks, json_parse(legacy_inputs));
        SfmJob restore_job = video_job(new_ws);
        restore_job.prep.inputs[0].path = moved_video.string();
        restore_job.prep.inputs[0].focal_factor = 0.0f;
        restore_record_inputs(read_dataset_record(new_ws.string()), restore_job.prep,
                              restore_job.camera_model);
        expect(restore_job.prep.inputs[0].focal_factor == 0.75f &&
                   restore_job.prep.mask_clicks.size() == 1 &&
                   restore_job.prep.mask_clicks[0].source == moved_video.string(),
               "missing absolute record path falls back to sibling filename and restores row + clicks");
        fs::remove_all(new_parent);
    }

    {
        // The lens table: a row per lens folder, "^" and automatic values.
        SfmJob j = video_job(ws);
        const std::vector<LensRow> rows = lens_rows(j.prep, j.camera_model);
        expect(rows.size() == 2 && rows[0].prefix == "cam0" && rows[1].prefix == "cam1" &&
                   rows[0].track == 0 && rows[1].track == 1,
               "a dual-fisheye clip has a lens row per track");
        auto resolve = [&](const SfmJob& job, const FactoryLookup& factory = {}) {
            return resolve_lens_rows(lens_rows(job.prep, job.camera_model), job.prep.inputs,
                                     first_lens_prior(job), factory, {});
        };
        j.init_focal_px = 1000.0f;
        std::vector<LensResolved> r = resolve(j);
        expect(r[0].focal_px == 1000.0 && !r[0].focal.automatic && r[1].focal.shown == "^" &&
                   r[1].focal.automatic && r[1].focal_px == 1000.0,
               "a lens of the same model and no calibration follows the row above");
        expect(r[0].coeffs.size() == 8 && r[0].distortion.shown == "0" && r[1].distortion.shown == "^",
               "distortion starts at zero, then follows");
        j.prep.inputs[0].lens_priors["cam1"].focal = "0";
        r = resolve(j);
        expect(r[1].focal_px == 0.0 && !r[1].focal.automatic, "a typed 0 stops following");
        j.init_focal_exact = 1;
        j.prep.inputs[0].lens_priors["cam1"].focal = "^";
        r = resolve(j);
        expect(r[0].exact && r[1].exact, "a copied focal copies Exact");
        j.init_distortion = "0.1,0.2";
        r = resolve(j);
        expect(!r[0].distortion.error.empty() &&
                   r[0].distortion.error.find("8") != std::string::npos &&
                   r[0].distortion.error.find("sy1") != std::string::npos,
               "a wrong coefficient count names the model's count and order");
        j.init_distortion = "0";
        j.init_centre = "^";
        r = resolve(j);
        expect(r[0].distortion.error.empty() && !r[0].centre.error.empty(),
               "0 is no distortion; the first row has nothing above to copy");
        j.init_centre = "1.5,-2";
        r = resolve(j);
        expect(r[0].dx == 1.5 && r[0].dy == -2.0 && r[1].centre.shown == "^" && r[1].dx == 1.5,
               "a centre offset reads as dx,dy");

        // Factory calibrations fill what is not typed, and "^" where they agree.
        SfmJob f = video_job(ws);
        FactoryFit a, b;
        a.width = b.width = 3840;
        a.height = b.height = 3840;
        a.fx = a.fy = 1000.0;
        a.cx = a.cy = 1921.0;
        a.distortion.assign(8, 0.01);
        b = a;
        const FactoryLookup same = [&](const PrepInput&, const LensRow& row) -> const FactoryFit* {
            return row.track == 0 ? &a : &b;
        };
        r = resolve(f, same);
        expect(r[0].focal.factory && r[0].focal_px == 1000.0 && r[0].dx == 1.0 &&
                   r[1].focal.shown == "^" && r[1].distortion.shown == "^",
               "an identical calibration below reads as ^");
        b.fx = b.fy = 1010.0;
        r = resolve(f, same);
        expect(r[1].focal.factory && r[1].focal_px == 1010.0 && r[1].focal_ref_w == 3840,
               "a lens with its own calibration shows it");
        f.init_focal_px = 990.0f;
        r = resolve(f, same);
        expect(r[0].focal_px == 990.0 && r[0].focal_ref_w == 0 && r[0].distortion.factory,
               "a typed focal replaces the calibration's, and only that");
        f.init_focal_px = 0.0f;
        r = resolve(f, same);
        expect(r[0].exact && r[1].exact, "a factory calibration starts held");
        b.max_px = 8.5;
        r = resolve(f, same);
        expect(r[0].exact && r[1].exact, "... however loosely this model holds it");
        SfmJob un = f;
        un.init_focal_exact = 0;
        r = resolve(un, same);
        expect(!r[0].exact && r[0].auto_exact && r[0].focal.factory && r[0].focal_px == 1000.0 &&
                   r[1].exact,
               "the first row's Exact unticks like any other, its focal still the factory's");
        expect(!(model_fields(un) == model_fields(f)), "... which is a change to the model");
        f.init_factory = false;
        r = resolve(f, same);
        expect(r[0].has_factory && r[0].factory_off && !r[0].focal.factory && !(r[0].focal_px > 0) &&
                   !r[0].exact && r[1].factory_used && r[1].focal_px == 1010.0,
               "a lens whose factory calibration is off starts unknown; the next keeps its own");
        const StepFields fon = model_fields(f);
        f.prep.inputs[0].lens_priors["cam1"].factory = 0;
        r = resolve(f, same);
        expect(r[1].factory_off && !(model_fields(f) == fon), "... and a later row's switch is its own");
        f.init_factory = true;

        // A photo folder the run splits: a row per group, its EXIF focal automatic.
        SfmJob ph = video_job(ws);
        ph.camera_model = "opencv";
        ph.prep.inputs = {PrepInput{}};
        ph.prep.inputs[0].path = "/photos/hall";
        PhotoScan scan;
        PhotoGroup land, port;
        land.width = port.height = 5616;
        land.height = port.width = 3744;
        land.exif_camera = port.exif_camera = "Canon-Canon EOS 5D Mark II";
        land.focal = port.focal = 3637;
        land.focal_lo = port.focal_lo = 3637;
        land.focal_hi = port.focal_hi = 3788;
        land.images = 1083;
        port.images = 190;
        scan.groups = {land, port};
        const PhotoGroupLookup look = [&](const PrepInput&, int, const std::string&) { return &scan; };
        std::vector<LensRow> pr = lens_rows(ph.prep.inputs, ph.prep.pano, ph.camera_model, look);
        expect(pr.size() == 2 && pr[0].split && pr[1].split && pr[0].group.width == 5616 &&
                   pr[1].lens == "@" + port.key() && pr[0].prefix == pr[1].prefix,
               "a folder of two frame sizes is a row per size");
        expect(lens_rows(ph.prep.inputs, ph.prep.pano, ph.camera_model, look, true).size() == 1,
               "... but one when every photo gets its own camera");
        scan.collection = true;
        expect(lens_rows(ph.prep.inputs, ph.prep.pano, ph.camera_model, look).size() == 1,
               "... and when the run would give them one anyway");
        scan.collection = false;
        std::vector<LensResolved> prr =
            resolve_lens_rows(pr, ph.prep.inputs, first_lens_prior(ph), {}, {});
        expect(prr[0].focal.exif && prr[0].focal_px == 3637 && !prr[0].exact && prr[1].focal.exif &&
                   prr[1].focal_ref_w == 3744,
               "each group starts at its EXIF focal, not held");
        scan.groups[1].width = land.width;
        scan.groups[1].height = land.height;
        scan.groups[1].rank = 1;
        scan.groups[0].members = std::make_shared<const std::vector<std::string>>(
            std::vector<std::string>{"/photos/hall/wide.jpg"});
        scan.groups[1].members = std::make_shared<const std::vector<std::string>>(
            std::vector<std::string>{"/photos/hall/tele.jpg"});
        const auto same_size = lens_rows(ph.prep.inputs, ph.prep.pano, ph.camera_model, look);
        std::vector<PreviewLens> lenses(3);
        lenses[1].photos = same_size[0].group.members;
        lenses[2].photos = same_size[1].group.members;
        expect(&preview_lens_for_frame(lenses, "", "/photos/hall/tele.jpg") == &lenses[2] &&
                   &preview_lens_for_frame(lenses, "", "/photos/hall/wide.jpg") == &lenses[1] &&
                   &preview_lens_for_frame(lenses, "", "/photos/hall/unknown.jpg") == &lenses[0],
               "the preview matches each same-size photo to its own group");
        SfmJob ph2 = ph;
        ph2.prep.inputs[0].lens_priors["@" + port.key()].focal = "3900";
        expect(!(model_fields(ph) == model_fields(ph2)),
               "a group's typed box is part of the model, read or not");

        // Flights of one drone: every row keeps the factory focal, not every other one.
        std::vector<LensRow> fl(3, pr[0]);
        for (LensRow& row : fl) row.split = false;
        const FactoryLookup one = [&](const PrepInput&, const LensRow&) { return &a; };
        const std::vector<LensResolved> flr =
            resolve_lens_rows(fl, ph.prep.inputs, first_lens_prior(ph), one, {});
        expect(flr[0].focal.factory && flr[0].exact && flr[1].focal.shown == "^" &&
                   flr[1].focal.factory && flr[1].exact && !flr[1].focal.exif &&
                   flr[2].focal.factory && flr[2].exact && flr[2].focal_px == 1000.0,
               "a factory focal shared with the row above is copied, not swapped for EXIF");

        // What is typed is part of the model; what is automatic is not.
        SfmJob g = video_job(ws), h = g;
        h.prep.inputs[0].lens_priors["cam1"].distortion = "0";
        expect(!(model_fields(g) == model_fields(h)), "a typed lens box is part of the model");
        const RecordInputs back = decode_record_inputs(
            json_parse(encode_record_inputs({h.prep.inputs, {}})));
        expect(back.rows.size() == 1 && back.rows[0].lens_priors.count("cam1") &&
                   back.rows[0].lens_priors.at("cam1").distortion == "0",
               "the record keeps the lens table's rows");
    }
    // ---- saved dataset folders (in-dataset, external, legacy fallback) ------
    {
        const fs::path ext = ws.string() + "_ext_photos";
        const fs::path ext_masks = ws.string() + "_ext_masks";
        fs::remove_all(ext);
        fs::remove_all(ext_masks);
        touch(ext / "0001.jpg");
        touch(ext_masks / "0001.jpg.png");

        fs::remove_all(ws);
        fs::create_directories(ws);
        write_record_folders(ws.string(), {"images", "", false});
        RecordFolders got = resolve_record_folders(read_dataset_record(ws.string()), ws.string());
        expect(got.image_dir == "images" && got.mask_dir.empty() && !got.mask_flipped,
               "workspace-relative image_dir stays relative");

        write_record_folders(ws.string(), {".", "", false});
        got = resolve_record_folders(read_dataset_record(ws.string()), ws.string());
        expect(got.image_dir == ".", "root image_dir '.' stays relative");

        write_record_folders(ws.string(), {ext.string(), ext_masks.string(), true});
        got = resolve_record_folders(read_dataset_record(ws.string()), ws.string());
        expect(!got.image_dir.empty() && fs::equivalent(fs::u8path(got.image_dir), ext) &&
                   !got.mask_dir.empty() && fs::equivalent(fs::u8path(got.mask_dir), ext_masks) &&
                   got.mask_flipped,
               "external image and mask folders round-trip through .spirula-dataset.json");

        // Legacy records without `folders` still recover InPlace image_dir.
        fs::remove_all(ws);
        SfmJob in_place = video_job(ws);
        in_place.prep.inputs.clear();
        PrepInput photos;
        photos.path = ext.string();
        photos.is_video = false;
        photos.camera_model = "opencv";
        in_place.prep.inputs.push_back(photos);
        in_place.prep.photo_import = PhotoImport::InPlace;
        StepRecorder sr(ws.string(), DatasetRecord{});
        sr.begin(Step::Model, model_fields(in_place));
        sr.finish(Step::Model);
        got = resolve_record_folders(read_dataset_record(ws.string()), ws.string());
        expect(!got.image_dir.empty() && fs::equivalent(fs::u8path(got.image_dir), ext),
               "legacy model record with InPlace image_dir resolves without folders key");

        fs::remove_all(ws);
        const bool all[kNumSteps] = {true, true, true, true, true};
        write_record_settings(ws.string(), R"({"photo_import": 3})",
                              encode_record_inputs({in_place.prep.inputs, {}}, ws.string()), all);
        got = resolve_record_folders(read_dataset_record(ws.string()), ws.string());
        expect(!got.image_dir.empty() && fs::equivalent(fs::u8path(got.image_dir), ext),
               "legacy settings/inputs record with InPlace photo_import resolves image_dir");

        fs::remove_all(ext);
        fs::remove_all(ext_masks);
    }

    {
        // A bag of four kinds of camera: each folder's model, and one a row chose.
        namespace rb = spirula::rosbag;
        auto scan = std::make_shared<rb::BagScan>();
        auto cam = [&](const std::string& topic, int w, int h, int64_t shift) {
            rb::TopicScan t;
            t.topic = topic;
            t.role = rb::Role::Camera;
            t.width = w;
            t.height = h;
            for (int64_t k = 0; k < 20; k++) t.stamps.push_back(k * 100000000 + shift);
            scan->topics.push_back(t);
            return &scan->topics.back();
        };
        cam("/fisheye_left/image_raw", 800, 800, 0);
        rb::TopicScan* front = cam("/front_camera/image_raw", 960, 720, 31000000);
        front->calib.valid = true;
        front->calib.model = "PINHOLE";
        front->calib.params = {480, 480, 480, 360};
        cam("/theta/image_raw", 1920, 960, 57000000);
        cam("/usb_cam/image_raw", 640, 480, 83000000);
        SfmJob j = made;
        PrepInput& in = j.prep.inputs[0];
        in = PrepInput{};
        in.path = "mixed.bag";
        in.is_bag = in.is_video = true;
        in.bag.rig = false;
        in.bag_scan = scan;
        in.camera_model = bag_lens_model(in);
        bag_start_lenses(in);
        expect(bag_folders(in) == std::vector<std::string>{"fisheye_left", "front_camera", "theta", "usb_cam"} &&
                   in.camera_model == "opencv-fisheye" &&
                   bag_folder_lenses(in, in.camera_model) ==
                       std::vector<std::string>{"opencv-fisheye", "pinhole", "equirectangular", "opencv"},
               "a bag's cameras each start as their own model; one stating nothing is a plain lens");
        j.prep.track_camera = true;
        auto tracked = [&](const std::string& folder) {
            for (const StepField& f : frames_fields(j.prep))
                if (f.key == "track_model" && f.scope.find(folder) != std::string::npos) return f.value;
            return std::string();
        };
        const StepFields frames = frames_fields(j.prep);
        for (int64_t& stamp : scan->topics.back().stamps) stamp /= 2;
        const StepFields mixed_rate = frames_fields(j.prep);
        expect(std::any_of(mixed_rate.begin(), mixed_rate.end(),
                          [](const StepField& f) { return f.key == "bag_stride" && f.scope == "usb_cam"; }),
               "a faster bag group invalidates frames from the shared-stride extractor");
        for (int64_t& stamp : scan->topics.back().stamps) stamp *= 2;
        in.bag.models["usb_cam"] = "opencv-fisheye";
        expect(bag_folder_lens(in, "usb_cam", in.camera_model) == "opencv-fisheye" &&
                   tracked("usb_cam") == "opencv-fisheye" &&
                   tracked("theta") == "equirectangular" && tracked("front_camera") == "pinhole" &&
                   !(frames == frames_fields(j.prep)),
               "a bag camera's chosen model is its own, and a tracked one's change re-extracts frames");
        const auto saved = encode_record_inputs({j.prep.inputs, {}}, ws.string());
        DatasetRecord rec;
        rec.inputs = json_parse(saved);
        SfmJob back = j;
        back.prep.inputs[0].bag.models.clear();
        restore_record_inputs(rec, back.prep, back.camera_model);
        expect(back.prep.inputs[0].bag.models == in.bag.models, "a bag camera's chosen model is kept in the record");

        PrepJob nested = j.prep;
        nested.inputs[0].subdir = "capture";
        nested.inputs[0].bag.lidar = "/points";
        const StepFields current = frames_fields(nested);
        StepFields previous = current;
        for (StepField& f : previous)
            if (f.key == "bag_lidar") f.value = "/points auto v2";
        expect(!(current == previous), "a nested bag with old LiDAR anchor paths needs new extraction");

        // "Same as above" within the bag, and for the row below it.
        in.bag.models["front_camera"] = "";
        in.bag.models["usb_cam"] = "";
        expect(bag_folder_lenses(in, "opencv-fisheye") ==
                   std::vector<std::string>{"opencv-fisheye", "opencv-fisheye", "equirectangular", "equirectangular"},
               "a bag camera left as the one above follows it");
        in.camera_model = "pinhole";
        expect(bag_folder_lens(in, "front_camera", in.camera_model) == "pinhole" && tracked("front_camera") == "pinhole",
               "and follows a change to the bag's own row");
        PrepInput clip;
        clip.path = "after.mp4";
        clip.is_video = true;
        clip.subdir = "after";
        j.prep.inputs.push_back(clip);
        j.prep.inputs[0].subdir = "bag";
        j.prep.lens_model = j.camera_model = "pinhole";
        const std::vector<CameraGroup> rows = camera_groups(j.prep.inputs);
        auto clip_track = [&] {
            for (const StepField& f : frames_fields(j.prep))
                if ((f.key == "track_model" || f.key == "track_lens") && f.scope.find("after") != std::string::npos)
                    return f.value;
            return std::string();
        };
        expect(camera_group_models(j.prep.inputs, rows, "pinhole").back() == "equirectangular" &&
                   input_lens(j.prep, j.prep.inputs[1]) == "equirectangular" && clip_track() == "equirectangular",
               "the row below a bag follows its last camera, in the track too");
        j.prep.inputs[0].bag.models["usb_cam"] = "opencv-fisheye";
        expect(input_lens(j.prep, j.prep.inputs[1]) == "opencv-fisheye" && clip_track() == "opencv-fisheye",
               "whatever that camera is fitted with");
    }

    {
        // Separate lenses share frame selection and rig geometry.
        PrepJob j;
        j.video_fps = 2.0f;
        j.sharp_window = 3;
        for (const char* name : {"VID_00", "VID_10"}) {
            PrepInput v;
            v.path = std::string("/captures/") + name + ".insv";
            v.subdir = name;
            v.is_video = true;
            v.video_tracks = 1;
            v.rig = kRigNone;
            v.camera_model = "thin-prism-fisheye";
            j.inputs.push_back(v);
        }
        expect(synced_video_rigs(j).empty(), "unrigged split videos form no synced video rig");
        const StepFields unsynced = frames_fields(j);

        j.inputs[0].rig = j.inputs[1].rig = kRigFirstShared;
        const std::vector<SyncedVideoRig> synced = synced_video_rigs(j);
        expect(synced.size() == 1 && synced[0].inputs == std::vector<size_t>({0, 1}),
               "two split videos on Rig A form a synced video rig");
        const StepFields rigged = frames_fields(j);
        expect(!(rigged == unsynced),
               "assigning split videos to one rig invalidates previously unsynced frames");
        j.sync_tracks = false;
        expect(!(frames_fields(j) == rigged),
               "toggling sync_tracks on a shared video rig invalidates frames");
        j.sync_tracks = true;

        j.inputs[1].fps = 4.0f;
        expect(synced_video_rigs(j).empty(), "mismatched fps disables cross-video rig sync");
        j.inputs[1].fps = 0.0f;
        j.inputs[1].clip_start = 1.5;
        expect(synced_video_rigs(j).empty(), "mismatched clip_start disables cross-video rig sync");

        j.inputs[1].clip_start = 0.0;
        j.sync_tracks = false;
        const SharedRigVideoSync warn =
            shared_rig_video_sync(j.inputs, j, kRigFirstShared);
        expect(warn.per_file_selection && !warn.mismatched,
               "independent sharpness selection on a shared rig warns");
        j.sharp_window = 1;
        expect(!shared_rig_video_sync(j.inputs, j, kRigFirstShared).any(),
               "setting sharpness_window = 1 at fixed fps clears sync warning");
        j.sync_tracks = true;
        j.inputs[1].motion = kMotionOwn;
        expect(shared_rig_video_sync(j.inputs, j, kRigFirstShared).mismatched,
               "a fixed-rate rig lead warns when its follower adapts");
        j.adaptive_fps = true;
        expect(shared_rig_video_sync(j.inputs, j, kRigFirstShared).mismatched,
               "videos with separate motion budgets warn even at the same rate");
        j.inputs[1].motion = kMotionOff;
        expect(shared_rig_video_sync(j.inputs, j, kRigFirstShared).mismatched,
               "an adaptive rig lead warns when its follower uses a fixed rate");
        j.inputs[1].motion = kMotionAbove;
        j.adaptive_fps = false;
        j.sync_tracks = false;
        j.inputs[1].fps = 4.0f;
        expect(shared_rig_video_sync(j.inputs, j, kRigFirstShared).mismatched,
               "mismatched per-video fps on a shared rig is flagged");
        j.inputs[1].fps = 0.0f;
        j.inputs[1].track = 1;
        expect(shared_rig_video_sync(j.inputs, j, kRigFirstShared).mismatched && synced_video_rigs(j).empty(),
               "so is one of its videos chosen by SLAM");
        j.track_camera = true;
        j.sync_tracks = true;
        expect(synced_video_rigs(j).size() == 1, "... while both on SLAM share their instants");
        j.inputs[1].track_overlap = 0.6f;
        expect(synced_video_rigs(j).empty(), "... unless they overlap differently");
        j.track_camera = false;
        j.inputs[1].track = 0;
        j.inputs[1].track_overlap = 0.0f;
        j.inputs[1].fps = -1.0f;

        maybe_default_dual_fisheye(j.inputs, camera_groups(j.inputs), j, kRigFirstShared);
        expect(j.inputs[0].rig_dual_fisheye && j.inputs[1].rig_dual_fisheye,
               "two 1-track dual-fisheye videos on a shared rig default to dual-fisheye");
        PrepInput other;
        other.path = "other.mp4";
        other.subdir = "other";
        other.is_video = true;
        other.video_tracks = 1;
        other.rig = kRigFirstShared + 1;
        j.inputs.push_back(other);
        const auto groups = camera_groups(j.inputs);
        set_camera_group_rig(j.inputs, groups, groups[1], other.rig);
        maybe_default_dual_fisheye(j.inputs, groups, j, other.rig);
        expect(j.inputs[0].rig == kRigFirstShared && j.inputs[1].rig == other.rig &&
                   !j.inputs[0].rig_dual_fisheye && !j.inputs[1].rig_dual_fisheye &&
                   !j.inputs[2].rig_dual_fisheye,
               "moving one lens clears the old geometry without applying it to the new pair");
        // Sequential 2-track takes on a shared rig keep per-file rigs and are excluded.
        PrepJob takes;
        takes.video_fps = 2.0f;
        for (const char* name : {"take1.insv", "take2.insv"}) {
            PrepInput v = insv();
            v.path = std::string("/captures/") + name;
            v.subdir = name;
            v.rig = kRigFirstShared;
            takes.inputs.push_back(v);
        }
        expect(synced_video_rigs(takes).empty(),
               "sequential 2-track takes on one rig are not cross-file synced pairs");
        expect(!shared_rig_video_sync(takes.inputs, takes, kRigFirstShared).any(),
               "sequential 2-track takes on a shared rig do not false-warn");
    }
    fs::remove_all(ws);
    std::printf(g_failures ? "\nFAILED: %d\n" : "\nall passed\n", g_failures);
    return g_failures ? 1 : 0;
}
