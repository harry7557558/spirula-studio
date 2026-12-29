// The manifest and the YAML subset under it.
//
// Two things have to hold for a file people edit by hand: what YAML says is
// what the config gets, and the same capture written as JSON says the same
// thing -- so a Python script and a text editor are interchangeable.
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <set>
#include <string>
#include <vector>

#include "core/RelativePath.h"
#include "data/Yaml.h"
#include "sfm/Pipeline.h"
#include "sfm/core/LensCalibration.h"
#include "sfm/core/Exif.h"
#include "sfm/core/Manifest.h"
#include "sfm/core/Rig.h"
#include "sfm/core/SensorLog.h"
#include "sfm/slam/Trajectory.h"
#include "sfm/tests/TestMain.h"

using namespace sfm;

static int fails = 0;

static void check(bool ok, const std::string& what) {
    if (!ok) {
        std::fprintf(stderr, "FAIL: %s\n", what.c_str());
        fails++;
    }
}

static void write_file(const std::string& path, const std::string& text) {
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    f << text;
}

static int cmdManifestTest(int, char**) {
    const std::string dir = "sfm_manifest_test.tmp";
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir, ec);

    // A piece can reuse its own stamped features without a GPU. Its absent
    // collision partners still determine the names, and another piece's
    // features in the same output directory must survive.
    {
        namespace fs = std::filesystem;
        const fs::path images = fs::path(dir) / "photos", out = fs::path(dir) / "features";
        const auto list = dir + "/photos.json";
        for (const auto& root : {images, out}) {
            fs::create_directories(root / "a");
            fs::create_directories(root / "b");
        }
        write_file((images / "a/foo.png").string(), "");
        write_file((images / "a/foo.ppm").string(), "P6\n1 1\n255\nabc");
        write_file((images / "a/foo.ppm.ppm").string(), "");
        write_file((images / "b/foo.n.ppm").string(), "not an image");
        write_file((images / "b/foo.ppm").string(), "P6\n2 1\n255\nabcdef");
        const auto rows = extractionImages(images);
        check(rows.size() == 5 && rows[1].name == "a/foo.ppm" &&
                  rows[1].feature == "a/foo.ppm.bin" && rows[2].feature == "a/foo.ppm.ppm.bin" &&
                  rows[3].image_id == 4 && rows[4].image_id == 3 && rows[4].feature == "b/foo.bin",
              "full capture fixes nested collisions and ranks by feature file, not photo name");
        std::vector<Reconstruction> models(1);
        models[0].images[0].name = "a/foo.ppm";
        models[0].images[1].name = "a/foo.ppm.ppm";
        models[0].images[2].name = "b/foo";
        resolveImageNames(models, images.string());
        check(models[0].images.at(0).name == "a/foo.ppm" &&
                  models[0].images.at(1).name == "a/foo.ppm.ppm" &&
                  models[0].images.at(2).name == "b/foo.ppm",
              "model outputs round-trip both collision-expanded and legacy feature stems");
        fs::remove(images / "a/foo.png");
        fs::remove(images / "a/foo.ppm.ppm");
        FeatureSet f;
        f.width = f.height = 1;
        writeFeatures((out / "a/foo.ppm.bin").string(), f);
        writeFeatures((out / "a/foo.png.bin").string(), f);
        f.width = 2;
        writeFeatures((out / "b/foo.bin").string(), f);
        write_file(list, R"([{"name":"a/foo.png","take":false},{"name":"a/foo.ppm","take":true},
                             {"name":"a/foo.ppm.ppm","take":false},{"name":"b/foo.n.ppm","take":false},
                             {"name":"b/foo.ppm","take":true}])");
        SfmConfig config;
        ExtractStats stats;
        check(extractDirectory(images.string(), out, config, stats, true, nullptr, list) == 0 &&
                  stats.reused == 2 && !stats.unreadable && fs::exists(out / "a/foo.png.bin"),
              "extract reads only selected images and keeps sibling features");
        const fs::path masks = fs::path(dir) / "masks";
        fs::create_directories(masks / "a");
        const fs::path mask = masks / "a/foo.ppm.png";
        write_file(mask.string(), "P5\n1 1\n255\nx");
        const MaskIndex index(masks.string());
        check(index.find("a/foo.ppm", true) == mask.string() && index.find("b/foo.ppm", true).empty(),
              "a normalized mask belongs only to its camera, even when unique on the shard");
        f.width = 1;
        writeFeatures((out / "a/foo.ppm.bin").string(), f);
        config.mask_dir = masks.string();
        ExtractStats masked;
        check(extractDirectory(images.string(), out, config, masked, true, nullptr, list) == 0 &&
                  masked.reused == 2 && masked.masked_images == 1 && masked.unmasked_images == 1,
              "a same-name unmasked photo reuses its own unmasked features in a masked shard");
        write_file((masks / "a/other.png").string(), "");
        check(!index.find("a/other.jpg", true).empty(), "a normalized stem mask is accepted");
        config.mask_dir.clear();
        for (const char* bad : {
                 R"([])", R"([{"name":"a/foo.ppm","take":false}])",
                 R"([{"name":"a/foo.ppm","take":1}])",
                 R"([{"name":"a/foo.ppm","take":true,"extra":0}])",
                 R"([{"name":"a/foo.ppm","take":true},{"name":"a/foo.ppm","take":false}])",
                 R"([{"name":"a/foo.ppm","take":true},{"name":"b/missing.jpg","take":true}])",
                 R"([{"name":"b/foo.ppm","take":true},{"name":"a/foo.ppm","take":true}])",
                 R"([{"name":"../outside.jpg","take":false},{"name":"a/foo.ppm","take":true}])",
                 R"([{"name":"a/foo.ppm","take":true},{"name":"b/foo.n.ppm","take":true}])"}) {
            write_file(list, bad);
            ExtractStats rejected;
            check(extractDirectory(images.string(), out, config, rejected, true, nullptr, list) != 0 &&
                      !rejected.images && fs::exists(out / "a/foo.png.bin"),
                  std::string("reject before extraction: ") + bad);
        }
    }

    // ---- the YAML subset ----
    const JsonValue doc = yaml_parse(
        "# comment\n"
        "a: 1\n"
        "b: text with spaces\n"
        "c: \"quoted: colon\"\n"
        "d: 'it''s'\n"
        "e: [1, 2, {k: v}]\n"
        "f:\n"
        "  g: true\n"
        "  h: ~\n"
        "list:\n"
        "  - x: 1\n"
        "    y: 2\n"
        "  - x: 3\n"
        "after: done\n");
    check(doc.find("a")->as_int() == 1, "number");
    check(doc.find("b")->str == "text with spaces", "plain scalar keeps spaces");
    check(doc.find("c")->str == "quoted: colon", "a colon survives quoting");
    check(doc.find("d")->str == "it's", "'' is an escaped quote");
    check(doc.find("e")->arr.size() == 3 && doc.find("e")->arr[2].find("k")->str == "v",
          "flow sequence with a nested flow mapping");
    check(doc.find("f")->find("g")->b, "nested mapping");
    check(doc.find("f")->find("h")->is_null(), "~ is null");
    check(doc.find("list")->arr.size() == 2, "sequence of mappings");
    check(doc.find("list")->arr[0].find("y")->as_int() == 2,
          "a mapping's later keys line up under the first");
    check(doc.find("after")->str == "done", "the mapping resumes after a sequence");

    // A sequence at its key's own indent is what yaml_write emits, so the
    // reader has to take it back.
    const JsonValue flat = yaml_parse("k:\n- 1\n- 2\nnext: 3\n");
    check(flat.find("k")->arr.size() == 2, "sequence at the key's own indent");
    check(flat.find("next")->as_int() == 3, "and the next key after it");

    // Writers are fixed points, and JSON reads back as the same value.
    const std::string ytext = yaml_write(doc);
    const std::string jtext = json_write(doc);
    check(yaml_write(yaml_parse(ytext)) == ytext, "yaml_write round trips");
    check(yaml_write(yaml_parse(jtext)) == ytext, "json_write round trips to the same");

    bool threw = false;
    try {
        yaml_parse("a: 1\n\tb: 2\n");
    } catch (const std::exception&) {
        threw = true;
    }
    check(threw, "a tab in the indentation is an error");

    // ---- the manifest ----
    const std::string yml = dir + "/m.yaml";
    write_file(yml,
               "image_dir: pics\n"
               "mask_dir: cutouts\n"
               "camera_mode: single\n"
               "cameras:\n"
               "  - prefix: \"\"\n"
               "    model: opencv\n"
               "    focal: 800\n"
               "  - prefix: cam0\n"
               "    model: opencv-fisheye\n"
               "    focal: 350.5\n"
               "    from: factory\n"
               "    distortion: [0.1, -0.02]\n"
               "  - prefix: cam1\n"
               "    factory: false\n"
               "captures:\n"
               "  - prefix: cam0\n"
               "    telemetry: clip.insv\n"
               "    fps: 24\n"
               "rigs:\n"
               "  - name: dual\n"
               "    captures: [clip1, clip2]\n"
               "    members:\n"
               "      - prefix: cam0\n"
               "        rotation: [1, 0, 0, 0]\n"
               "        translation: [0, 0, 0]\n"
               "      - prefix: cam1\n"
               "        rotation: [0, 0, 1, 0]\n"
               "        translation: [0.03, 0, 0]\n"
               "        fixed: false\n"
               "  - members: [left, right]\n");
    Manifest m = manifest_read(yml);
    check(m.rigs.size() == 2 && m.rigs[0].name == "dual" && m.rigs[0].captures.size() == 2,
          "a rig with its captures");
    check(m.rigs[0].members.size() == 2 && m.rigs[0].members[0].has_ext &&
              m.rigs[0].members[1].has_ext && !m.rigs[0].members[1].ext_fixed &&
              std::fabs(m.rigs[0].members[1].ext.t.x - 0.03) < 1e-12 &&
              std::fabs(m.rigs[0].members[1].ext.R[0] + 1.0) < 1e-12,
          "a member's known extrinsic");
    check(m.rigs[1].members.size() == 2 && m.rigs[1].members[1].prefix == "right",
          "a rig of bare prefixes");
    check(m.captures.size() == 1 && m.captures[0].prefix == "cam0" && m.captures[0].fps == 24,
          "a capture's telemetry and frame rate");
    check(m.image_dir == "pics", "image_dir is kept as the file spells it");
    check(m.base_dir == dir, "and the manifest's own directory with it");
    check(m.camera_mode == "single", "camera_mode");
    check(m.cameras.size() == 3, "three camera groups");
    check(m.cameras[1].prefix == "cam0" && m.cameras[1].distortion.size() == 2 && m.cameras[1].factory,
          "the group's lens and distortion");
    {
        SfmConfig fc;
        std::string fdir;
        check(!m.cameras[2].factory && manifest_apply(m, fc, {}, fdir).empty() &&
                  std::any_of(fc.camera.overrides.begin(), fc.camera.overrides.end(),
                              [](const CameraOverride& o) { return o.prefix == "cam1" && o.no_factory; }),
              "a lens whose factory calibration is switched off");
        check(m.cameras[1].from_factory && !m.cameras[0].from_factory &&
                  std::any_of(fc.camera.overrides.begin(), fc.camera.overrides.end(),
                              [](const CameraOverride& o) { return o.prefix == "cam0" && o.from == FocalFrom::Factory; }),
              "a focal said to be the file's calibration, for the log");
    }

    // The same capture as JSON is the same manifest.
    const std::string jsn = dir + "/m.json";
    write_file(jsn, manifest_write(m, /*json=*/true));
    Manifest mj = manifest_read(jsn);
    check(manifest_write(mj) == manifest_write(m), "YAML and JSON describe the same capture");
    write_file(dir + "/m2.yaml", manifest_write(m));
    check(manifest_write(manifest_read(dir + "/m2.yaml")) == manifest_write(m),
          "a written manifest reads back");

    {
        auto colored = m;
        colored.image_colors["."] = {"Rec.709", false};
        colored.image_colors["cam0"] = {"Rec.2020", true};
        colored.image_colors["cam1"] = {};
        colored.point_color = spirula::ImageColor{"ACEScg", true};
        write_file(dir + "/color.yaml", manifest_write(colored));
        SfmConfig color_config;
        std::string color_dir;
        check(manifest_apply(manifest_read(dir + "/color.yaml"), color_config, {}, color_dir).empty(),
              "per-source colors survive the SfM manifest");
        const auto* cam0 = spirula::image_color_for(color_config.image_colors, "cam0/lens/photo.exr");
        const auto* cam1 = spirula::image_color_for(color_config.image_colors, "cam1/photo.tif");
        check(cam0 && cam0->gamut == "Rec.2020" && cam0->linear == true &&
                  cam1 && cam1->gamut.empty() && !cam1->linear,
              "a source can override the gamut or use file metadata independently");
        check(color_config.point_color && color_config.point_color->gamut == "ACEScg" &&
                  color_config.point_color->linear == true,
              "point cloud output color is independent of image input colors");
        check(stageSignature(color_config, CMD_EXTRACT) != stageSignature(SfmConfig{}, CMD_EXTRACT),
              "SfM extraction records per-source colors in its resume signature");
    }

    // ---- precedence ----
    SfmConfig cfg;
    std::string image_dir;
    check(manifest_apply(m, cfg, {}, image_dir).empty(), "apply succeeds");
    check(image_dir == (std::filesystem::path(dir) / "pics").string(),
          "a relative image_dir resolves against the manifest");
    check(cfg.camera_model == "opencv", "the dataset-wide entry sets --camera-model");
    check(cfg.focal == 800, "and the dataset-wide focal");
    check(cfg.camera.overrides.size() == 2 && cfg.camera.overrides[0].prefix == "cam0",
          "a prefixed entry becomes an override");
    check(cfg.camera.overrides[0].has_focal && cfg.camera.overrides[0].focal == 350.5,
          "with its focal");
    check(cfg.telemetry_inputs.size() == 1 &&
              cfg.telemetry_inputs[0].path == (std::filesystem::path(dir) / "clip.insv").string(),
          "a capture's telemetry resolves against the manifest");
    check(cfg.rigs.size() == 2 && cfg.rigs[0].captures[1] == "clip2", "the rigs reach the config");
    {
        // The definitions against a tree: captures key frames apart, the bare
        // rig pairs by name, and a conflict is refused.
        std::vector<std::string> names = {"clip1/cam0/00001.jpg", "clip1/cam1/00001.jpg",
                                          "clip2/cam0/00001.jpg", "clip2/cam1/00001.jpg",
                                          "clip2/cam1/00002.jpg", "left/a.jpg", "right/a.jpg"};
        RigTable t = buildRigTable(names, cfg.rigs);
        check(t.rigs.size() == 2 && t.rigs[0].frames.size() == 3 && t.rigs[1].frames.size() == 1,
              "frames keyed by capture and name");
        check(t.slot(0).valid() && t.slot(1).valid() && t.slot(0).frame == t.slot(1).frame &&
                  t.slot(2).frame != t.slot(0).frame,
              "one stem in two captures is two frames");
        check(t.slot(4).valid() && t.rigs[0].frames[t.slot(4).frame][0] == kNoImage,
              "a frame missing a lens keeps the slot empty");
        std::vector<RigDef> clash = cfg.rigs;
        RigDef again;
        again.members = {RigMemberDef{"left"}, RigMemberDef{"clip1/cam0"}};
        clash.push_back(again);
        bool refused = false;
        try {
            buildRigTable(names, clash);
        } catch (const std::exception&) {
            refused = true;
        }
        check(refused, "an image claimed by two rigs is refused");
    }

    SfmConfig cfg2;
    cfg2.camera_model = "radial";
    cfg2.mask_dir = "given";
    std::string image_dir2 = "given/images";
    const std::set<std::string> seen = {"camera-model", "masks", "camera-mode"};
    check(manifest_apply(m, cfg2, seen, image_dir2).empty(), "apply with flags set");
    check(cfg2.camera_model == "radial", "a --camera-model flag beats the file");
    check(cfg2.mask_dir == "given", "a --masks flag beats the file");
    check(image_dir2 == "given/images", "a positional image directory beats the file");
    check(cfg2.camera_mode != "single", "a --camera-mode flag beats the file");

    // A standalone worker receives the capture's sensors and feature files,
    // not the frames. The same file must also drive a later map on another host.
    {
        const std::string capture = dir + "/capture.json";
        write_file(capture, R"({
            "image_dir":"absent", "camera_mode":"folder",
            "cameras":[{"model":"opencv"}],
            "rigs":[{"members":["left","right"]}],
            "sequences":[{"members":["left","right"]}],
            "captures":[{"prefix":"left","telemetry":"left.sensors","imu":false},
                        {"prefix":"right","track":"right.track"}]
        })");
        LensCalibration lens;
        lens.form = LensForm::OpenCV;
        lens.width = 800;
        lens.height = 600;
        lens.fx = lens.fy = 530;
        lens.cx = 400;
        lens.cy = 300;
        write_file(dir + "/left.sensors", sensor_log_text(Telemetry{}, {lens}));
        slam::Trajectory trajectory;
        trajectory.fps = 24;
        trajectory.lenses.resize(1);
        trajectory.lens_cameras.push_back(Camera::defaultFor(1, 320, 240, 210));
        check(slam::writeTrajectory(dir + "/right.track", trajectory), "write the capture's track");

        MatchesDatabase db;
        db.images = {{"left/0001", 0}, {"right/0001", 0}};
        std::vector<FeatureSet> features(2);
        features[0].width = 800;
        features[0].height = 600;
        features[1].width = 640;
        features[1].height = 480;
        for (uint32_t cmd : {CMD_MATCH, CMD_MAP}) {
            SfmConfig stage;
            const auto error = finalizeStageConfig(stage, cmd, {}, capture);
            check(error.empty(), "standalone capture: " + error);
            check(stage.camera.model == CamModel::OpenCV && stage.camera.mode_explicit &&
                      stage.mapper.camera_model == CamModel::OpenCV && stage.rigs.size() == 1 &&
                      stage.sequences.size() == 1 && stage.telemetry_inputs.size() == 2 &&
                      !stage.telemetry_inputs.front().imu &&
                      stage.mapper.init_min_tri_angle_deg == MapperOptions().init_min_tri_angle_deg / 2,
                  "camera, rig, sequence defaults and sensor switches precede stage finalization");
            const auto tracks = loadTracks(stage);
            applyFeatureLenses(stage.camera, stage.telemetry_inputs, tracks, db, features);
            const auto setup = buildCameras(db.images, features, stage.camera);
            check(tracks.size() == 1 && setup.count() == 2 &&
                      setup.cameras.at(setup.ids[0]).focal() == 530 &&
                      setup.cameras.at(setup.ids[1]).focal() == 420,
                  "telemetry and scaled track intrinsics survive without image files");

            SfmConfig explicit_cfg;
            explicit_cfg.camera_model = "radial";
            explicit_cfg.focal = 965;
            explicit_cfg.image_dir = "local/images";
            explicit_cfg.mapper.init_min_tri_angle_deg = 11;
            const std::set<std::string> flags = {"camera-model", "focal", "images", "init-min-tri-angle"};
            check(finalizeStageConfig(explicit_cfg, cmd, flags, yml).empty() &&
                      explicit_cfg.camera.model == CamModel::Radial && explicit_cfg.camera.focal == 965 &&
                      explicit_cfg.image_dir == "local/images" && explicit_cfg.camera.overrides.size() == 2,
                  "explicit stage settings win without dropping the file's per-camera settings");
            SfmConfig bad;
            write_file(dir + "/invalid.json", R"({"camera_mode":"unknown"})");
            check(!finalizeStageConfig(bad, cmd, {}, dir + "/invalid.json").empty(),
                  "reject an invalid capture before starting a stage");
        }
        SfmConfig map;
        map.mapper.init_min_tri_angle_deg = 11;
        map.metric_gps = "full";
        check(finalizeStageConfig(map, CMD_MAP, {"init-min-tri-angle"}, capture).empty() &&
                  map.mapper.init_min_tri_angle_deg == 11 &&
                  map.image_dir == (std::filesystem::path(dir) / "absent").string(),
              "the manifest supplies images before GPS validation but cannot override the seed angle");
    }

    // --no-masks against a manifest that names a mask_dir. The flag has to
    // CLAIM the field, not merely clear it: the file fills in afterwards, and
    // a run told to keep features out of the masks got them back this way.
    {
        write_file(dir + "/masked.yaml",
                   "image_dir: images\nmask_dir: masks\n");
        AutoRequest req;
        const std::string err = parse_auto_args(
            {dir + "/images", "-o", dir + "/out", "--manifest",
             dir + "/masked.yaml", "--no-masks"},
            req);
        check(err.empty(), "--no-masks with a manifest parses");
        check(req.cfg.mask_dir.empty(), "--no-masks beats a manifest's mask_dir");
        check(req.in.mask_dir_explicit,
              "and no sibling masks/ is looked for either");

        AutoRequest req2;
        check(parse_auto_args({dir + "/images", "-o", dir + "/out", "--manifest",
                               dir + "/masked.yaml"},
                              req2)
                  .empty(),
              "the same manifest without the flag parses");
        check(!req2.cfg.mask_dir.empty(),
              "and then the manifest's mask_dir is what is used");
    }

    // Sensors held back per capture and per folder: on unless said, and a
    // switch left on signs nothing, so earlier resume states still match.
    {
        write_file(dir + "/sensors.yaml",
                   "captures:\n"
                   "  - prefix: a\n"
                   "    telemetry: a.insv\n"
                   "    imu: false\n"
                   "  - prefix: b\n"
                   "    telemetry: b.mp4\n"
                   "    lens: false\n"
                   "exif:\n"
                   "  - prefix: drone/\n"
                   "    attitude: false\n"
                   "  - prefix: .\n"
                   "    gps: false\n");
        const Manifest s = manifest_read(dir + "/sensors.yaml");
        check(s.captures.size() == 2 && !s.captures[0].imu && s.captures[0].gps &&
                  s.captures[1].imu && s.captures[1].gps && s.captures[0].lens && !s.captures[1].lens,
              "a capture's IMU and lens switches, on when unsaid");
        check(s.exif.size() == 2 && s.exif[0].prefix == "drone" && s.exif[0].gps &&
                  !s.exif[0].attitude && s.exif[1].prefix.empty() && !s.exif[1].gps,
              "a folder's EXIF switches; '.' is the whole capture");
        write_file(dir + "/sensors2.yaml", manifest_write(s));
        check(manifest_write(manifest_read(dir + "/sensors2.yaml")) == manifest_write(s),
              "the switches survive a round trip");

        SfmConfig sc;
        std::string sd;
        check(manifest_apply(s, sc, {}, sd).empty() && sc.telemetry_inputs.size() == 2 &&
                  !sc.telemetry_inputs[0].imu && sc.telemetry_inputs[0].gps &&
                  sc.telemetry_inputs[1].imu && !sc.telemetry_inputs[1].lens,
              "a capture's switches reach the config");
        std::vector<TelemetryInput> stitched = sc.telemetry_inputs;
        check(collectLensPlans({stitched[1]}, dir, [](const std::string&) {
                  return std::vector<LensCalibration>(2);
              }).empty(),
              "a stitch's file lenses plan nothing");
        check(sc.exif_attitude_off == std::vector<std::string>{"drone"} &&
                  sc.exif_gps_off == std::vector<std::string>{""},
              "and a folder's, as prefixes");
        check(exifPrefixCovers({"drone"}, "drone/a.jpg") &&
                  !exifPrefixCovers({"drone"}, "drone2/a.jpg") && exifPrefixCovers({""}, "x.jpg"),
              "a prefix covers a folder, not a name it begins");

        SfmConfig on = sc;
        on.telemetry_inputs[0].imu = true;
        on.exif_gps_off.clear();
        on.exif_attitude_off.clear();
        check(stageSignature(sc, CMD_MATCH) != stageSignature(on, CMD_MATCH),
              "held-back sensors change what matching is signed with");
        SfmConfig none = on;
        none.telemetry_inputs.clear();
        check(stageSignature(on, CMD_MATCH) == stageSignature(none, CMD_MATCH),
              "sensors left on sign nothing");
    }

    // A rig kind fills in the extrinsics it implies and survives a round trip;
    // an explicit member refine does too.
    {
        write_file(dir + "/kind.yaml",
                   "rigs:\n"
                   "  - kind: dual-fisheye\n"
                   "    members: [cam0, cam1]\n"
                   "  - members:\n"
                   "      - prefix: v0\n"
                   "        rotation: [1, 0, 0, 0]\n"
                   "        translation: [0, 0, 0]\n"
                   "      - prefix: v1\n"
                   "        rotation: [0, 0, 1, 0]\n"
                   "        translation: [0, 0, 0]\n"
                   "        fixed: false\n"
                   "        refine: translation\n");
        Manifest k = manifest_read(dir + "/kind.yaml");
        check(k.rigs.size() == 2 && k.rigs[0].kind == "dual-fisheye" &&
                  k.rigs[0].members[1].has_ext && k.rigs[0].members[1].dof == kRigDofAxial &&
                  !k.rigs[0].members[1].ext_fixed &&
                  std::fabs(k.rigs[0].members[1].ext.R[0] + 1.0) < 1e-12 &&
                  std::fabs(k.rigs[0].members[1].ext.R[8] + 1.0) < 1e-12,
              "dual-fisheye: back to back, the baseline its only translation");
        check(k.rigs[1].members[1].dof == kRigDofTranslation, "refine: translation");
        write_file(dir + "/kind2.yaml", manifest_write(k));
        check(manifest_write(manifest_read(dir + "/kind2.yaml")) == manifest_write(k),
              "kind and refine read back");
        RigDef d;
        check(parseRigArg("dual-fisheye=a/cam0,a/cam1", d).empty() && d.kind == "dual-fisheye" &&
                  d.members.size() == 2 && d.members[1].prefix == "a/cam1" &&
                  d.members[1].dof == kRigDofAxial,
              "--rig dual-fisheye=...");
        write_file(dir + "/badkind.yaml", "rigs:\n  - kind: trifocal\n    members: [a, b]\n");
        bool bad_kind = false;
        try {
            manifest_read(dir + "/badkind.yaml");
        } catch (const std::exception& e) {
            bad_kind = std::string(e.what()).find("trifocal") != std::string::npos;
        }
        check(bad_kind, "an unknown rig kind names itself");
    }

    // An unknown lens is caught where it is written, not 40 minutes in.
    write_file(dir + "/bad.yaml", "cameras:\n  - prefix: cam0\n    model: banana\n");
    threw = false;
    try {
        manifest_read(dir + "/bad.yaml");
    } catch (const std::exception& e) {
        threw = std::string(e.what()).find("banana") != std::string::npos;
    }
    check(threw, "an unknown camera model names itself in the error");

    {
        const std::string calibrated = dir + "/calibrated.yaml";
        write_file(calibrated,
                   "camera_mode: folder\ncameras:\n"
                   "  - prefix: cam0\n    model: opencv-fisheye\n"
                   "    params: [900, 910, 1200, 1190, 0.1, -0.02, 0.003, -0.0004]\n"
                   "  - prefix: cam1\n    model: opencv-fisheye\n"
                   "    params: [920, 930, 1240, 1210, 0.2, -0.03, 0.004, -0.0005]\n");
        Manifest cm = manifest_read(calibrated);
        for (bool json : {false, true}) {
            write_file(dir + "/roundtrip.yaml", manifest_write(cm, json));
            check(manifest_read(dir + "/roundtrip.yaml").cameras[0].params ==
                      cm.cameras[0].params,
                  "full calibration round trips through YAML and JSON");
        }
        SfmConfig cc;
        std::string ci;
        check(manifest_apply(cm, cc, {}, ci).empty() && cc.finalize(CMD_AUTO).empty(),
              "full calibration reaches the camera setup");
        std::vector<ImageEntry> images = {{"cam0/a.jpg", 0}, {"cam1/a.jpg", 0}};
        std::vector<FeatureSet> feats(2);
        for (FeatureSet& f : feats) {
            f.width = f.height = 2464;
            f.extract_width = f.extract_height = 1232;
            f.exif_focal = 2000;
        }
        CameraSetup setup = buildCameras(images, feats, cc.camera);
        auto matches = [&](const CameraSetup& s, size_t i, const std::vector<double>& expected) {
            double p[12]{};
            const Camera& cam = s.cameras.at(s.ids[i]);
            packColmap(cam, p);
            return std::vector<double>(p, p + expected.size()) == expected &&
                   cam.width == 2464 && cam.height == 2464;
        };
        check(setup.count() == 2 && matches(setup, 0, cm.cameras[0].params) &&
                  matches(setup, 1, cm.cameras[1].params),
              "anisotropic focal and off-centre principal point stay in source pixels");
        check(setup.focal_known.count(setup.ids[0]) && setup.focal_given.count(setup.ids[1]),
              "complete calibrations suppress focal search");
        MatchesDatabase db;
        db.images = images;
        storeCameraSetup(db, setup);
        writeMatches(dir + "/calibrated.bin", db);
        MatchesDatabase reread = readMatches(dir + "/calibrated.bin");
        CameraSetup restored;
        check(loadCameraSetup(reread, restored) &&
                  matches(restored, 0, cm.cameras[0].params) &&
                  matches(restored, 1, cm.cameras[1].params),
              "calibration survives the match-to-map file boundary");
        check(!reread.sensor_calibration, "an uncalibrated match file has no sensor sample");
        const std::string legacy = dir + "/legacy.bin";
        writeMatches(legacy, db);
        std::filesystem::resize_file(legacy, std::filesystem::file_size(legacy) - 1);
        {
            std::fstream f(legacy, std::ios::binary | std::ios::in | std::ios::out);
            const uint32_t version = 4;
            f.seekp(4);
            f.write((const char*)&version, 4);
        }
        check(!readMatches(legacy).sensor_calibration,
              "v4 matches load without sensor calibration provenance");
        db.sensor_calibration = std::vector<PairRotationObs>{{0, 1, {0, -1, 0, 1, 0, 0, 0, 0, 1}}};
        db.sensor_calibration_fingerprint = 0x123456789abcdef0ull;
        writeMatches(dir + "/calibrated.bin", db);
        reread = readMatches(dir + "/calibrated.bin");
        check(reread.sensor_calibration && reread.sensor_calibration->size() == 1 &&
                  reread.sensor_calibration->front().i == 0 &&
                  reread.sensor_calibration->front().j == 1 &&
                  reread.sensor_calibration->front().R_ji == db.sensor_calibration->front().R_ji,
              "pre-verification rotations survive the match-to-map file boundary exactly");
        check(reread.sensor_calibration_fingerprint == db.sensor_calibration_fingerprint,
              "sensor calibration provenance survives the file boundary");
        const std::string sample_path = dir + "/calibrated.bin";
        std::filesystem::resize_file(sample_path, std::filesystem::file_size(sample_path) - 8);
        reread = readMatches(sample_path);
        check(reread.sensor_calibration && reread.sensor_calibration_fingerprint == 0,
              "early v5 samples without provenance still load for recalibration");
        db.sensor_calibration->clear();
        writeMatches(dir + "/calibrated.bin", db);
        reread = readMatches(dir + "/calibrated.bin");
        check(reread.sensor_calibration && reread.sensor_calibration->empty(),
              "a failed sensor calibration stays distinct from a missing sample");
        const auto old_signature = stageSignature(cc, CMD_MATCH);
        cc.camera.overrides[0].params[2] += 1e-9;
        check(stageSignature(cc, CMD_MATCH) != old_signature,
              "changing only the principal point invalidates cached matches");

        SfmConfig prefixed;
        parseCameraOverride("cam0=800", OverrideKind::Focal, prefixed.camera.overrides);
        check(manifest_apply(cm, prefixed, {}, ci).empty() &&
                  prefixed.finalize(CMD_AUTO).empty(),
              "prefixed CLI override still applies");
        const auto pc = buildCameras(images, feats, prefixed.camera);
        check(pc.cameras.at(pc.ids[0]).fx == 800 && matches(pc, 1, cm.cameras[1].params),
              "a CLI camera entry wins over the same manifest prefix");

        cm.cameras.resize(1);
        cm.cameras[0].prefix.clear();
        SfmConfig global;
        global.focal = 850;
        check(manifest_apply(cm, global, {"focal"}, ci).empty() &&
                  global.finalize(CMD_AUTO).empty(),
              "dataset-wide calibration accepts the CLI focal override");
        const auto gc = buildCameras(images, feats, global.camera);
        const Camera& gcam = gc.cameras.at(gc.ids[0]);
        check(gcam.fx == 850 && gcam.fy == 850 && gcam.cx == 1200 && gcam.cy == 1190,
              "a dataset-wide CLI focal wins while preserving the principal point");

        for (const char* body : {
                 "params: [1, 2, 3, 4]",
                 "model: opencv-fisheye\n    params: [1, 2, 3, 4]",
                 "model: opencv-fisheye\n    params: [1, 0, 3, 4, 0, 0, 0, 0]",
                 "model: opencv-fisheye\n    params: [-1, 2, 3, 4, 0, 0, 0, 0]",
                 "model: opencv-fisheye\n    params: [1, 2, NaN, 4, 0, 0, 0, 0]",
                 "model: opencv-fisheye\n    params: [1, 2, 3, 4, 0, 0, 0, 0]\n    focal: 1",
                 "model: opencv-fisheye\n    params: [1, 2, 3, 4, 0, 0, 0, 0]\n    distortion: []"}) {
            write_file(dir + "/bad.yaml", "cameras:\n  - prefix: cam0\n    " + std::string(body) + "\n");
            bool rejected = false;
            try { manifest_read(dir + "/bad.yaml"); }
            catch (const std::exception&) { rejected = true; }
            check(rejected, "invalid or ambiguous full calibration is rejected");
        }
    }

    {
        // A principal point, per group from the manifest and the CLI, and dataset-wide.
        const std::string pp = dir + "/pp.yaml";
        write_file(pp, "cameras:\n  - prefix: cam0\n    focal: 1000\n"
                       "    principal_point: [1210, 1180]\n    exact: true\n");
        Manifest m = manifest_read(pp);
        check(m.cameras.size() == 1 && m.cameras[0].principal_point ==
                                           std::vector<double>({1210, 1180}),
              "a manifest principal point is read");
        for (bool json : {false, true}) {
            write_file(dir + "/pp_roundtrip.yaml", manifest_write(m, json));
            check(manifest_read(dir + "/pp_roundtrip.yaml").cameras[0].principal_point ==
                      m.cameras[0].principal_point,
                  "a principal point round trips through YAML and JSON");
        }
        SfmConfig c;
        std::string ci;
        parseCameraOverride("cam1=1300,1250", OverrideKind::PrincipalPoint, c.camera.overrides);
        c.principal_point = "1100,1105";
        check(manifest_apply(m, c, {}, ci).empty() && c.finalize(CMD_AUTO).empty(),
              "principal points reach the camera setup");
        std::vector<ImageEntry> images = {{"cam0/a.jpg", 0}, {"cam1/a.jpg", 0}, {"a.jpg", 0}};
        std::vector<FeatureSet> feats(3);
        for (FeatureSet& f : feats) f.width = f.height = 2464;
        const CameraSetup s = buildCameras(images, feats, c.camera);
        const Camera& c0 = s.cameras.at(s.ids[0]);
        const Camera& c1 = s.cameras.at(s.ids[1]);
        const Camera& c2 = s.cameras.at(s.ids[2]);
        check(c0.cx == 1210 && c0.cy == 1180 && c0.fx == 1000 && s.held.count(s.ids[0]),
              "a manifest group's principal point starts it, held with its focal");
        check(c1.cx == 1300 && c1.cy == 1250 && c2.cx == 1100 && c2.cy == 1105,
              "a CLI group's and the dataset-wide principal point start theirs");
        SfmConfig bad;
        check(!parseCameraOverride("cam0=1,2,3", OverrideKind::PrincipalPoint, bad.camera.overrides),
              "a principal point is two numbers");
        const auto before = stageSignature(c, CMD_MATCH);
        c.camera.overrides[0].cy += 1;
        check(stageSignature(c, CMD_MATCH) != before,
              "a group's principal point is part of the match signature");
    }

    {
        // Moving a dataset + sibling video keeps manifest paths and extract signatures working.
        const std::filesystem::path old_parent = std::filesystem::path(dir) / "old_parent";
        const std::filesystem::path old_ws = old_parent / "dataset";
        const std::filesystem::path new_parent = std::filesystem::path(dir) / "new_parent";
        const std::filesystem::path new_ws = new_parent / "dataset";
        std::filesystem::create_directories(old_ws / "images", ec);
        std::filesystem::create_directories(old_ws / "masks", ec);
        write_file((old_parent / "video.OSV").string(), "v");

        Manifest written;
        written.image_dir = spirula::relative_to_dir((old_ws / "images").string(), old_ws.string());
        written.mask_dir = spirula::relative_to_dir((old_ws / "masks").string(), old_ws.string());
        written.captures.push_back(
            {"", spirula::relative_to_dir((old_parent / "video.OSV").string(), old_ws.string()),
             24.0, 0.0, true, true});
        check(written.image_dir == "images" && written.mask_dir == "masks" &&
                  written.captures[0].telemetry == "../video.OSV",
              "manifest fields stored relative to workspace");
        write_file((old_ws / ".spirula_manifest.yaml").string(), manifest_write(written));

        std::filesystem::rename(old_parent, new_parent, ec);
        const Manifest moved = manifest_read((new_ws / ".spirula_manifest.yaml").string());
        SfmConfig moved_cfg;
        std::string moved_images;
        check(manifest_apply(moved, moved_cfg, {}, moved_images).empty(),
              "moved relative manifest applies");
        check(moved_images == (new_ws / "images").string() &&
                  moved_cfg.mask_dir == (new_ws / "masks").string() &&
                  moved_cfg.telemetry_inputs.size() == 1 &&
                  moved_cfg.telemetry_inputs[0].path == (new_parent / "video.OSV").string(),
              "moved relative manifest resolves images, masks, and sibling telemetry");
        SfmConfig unmoved_cfg;
        unmoved_cfg.mask_dir = (old_ws / "masks").string();
        check(stageSignature(unmoved_cfg, CMD_EXTRACT, old_ws.string()) ==
                  stageSignature(moved_cfg, CMD_EXTRACT, new_ws.string()),
              "moved manifest produces identical extract signature");
    }

    // ---- selectors: one group of a folder, as the GUI's lens table names it ----
    {
        write_file(dir + "/sel.yaml",
                   "cameras:\n"
                   "  - prefix: hall\n    size: 3744x5616\n    exif_camera: \"Canon-Canon EOS 5D Mark II\"\n"
                   "    exif_focal: [3600, 3800]\n    focal: 3800\n    exact: true\n"
                   "  - prefix: hall\n    exif_camera: \"Canon-Canon EOS 5D Mark II\"\n"
                   "    exif_focal: [3600, 3800]\n    focal: 3700\n"
                   "  - prefix: hall\n    exif_camera: \"\"\n    exif_focal: 0\n    focal: 3000\n");
        const Manifest m = manifest_read(dir + "/sel.yaml");
        check(m.cameras.size() == 3 && m.cameras[0].size[1] == 5616 && m.cameras[1].has_exif_camera &&
                  m.cameras[1].exif_focal.size() == 2 && m.cameras[2].exif_focal[1] == 0,
              "selectors read");
        write_file(dir + "/sel2.yaml", manifest_write(m));
        const Manifest back = manifest_read(dir + "/sel2.yaml");
        check(back.cameras.size() == 3 && back.cameras[0].size[0] == 3744 &&
                  back.cameras[1].exif_camera == "Canon-Canon EOS 5D Mark II" &&
                  back.cameras[2].has_exif_camera && back.cameras[2].exif_camera.empty(),
              "selectors round trip");
        SfmConfig c;
        std::string ci;
        check(manifest_apply(m, c, {}, ci).empty() && c.finalize(CMD_AUTO).empty(), "selectors apply");
        std::vector<ImageEntry> images = {{"hall/a", 0}, {"hall/b", 0}, {"hall/c", 0}, {"hall/d", 0},
                                          {"yard/e", 0}};
        std::vector<FeatureSet> feats(5);
        for (FeatureSet& f : feats) {
            f.width = 5616;
            f.height = 3744;
            f.exif_focal = 3637;
            f.exif_camera = "Canon-Canon EOS 5D Mark II-5616x3744";
        }
        feats[1].exif_focal = 3788;                           // 25 mm: the same zoom setting
        std::swap(feats[2].width, feats[2].height);           // portrait
        feats[2].exif_camera = "Canon-Canon EOS 5D Mark II-3744x5616";
        feats[3].exif_focal = 0;                              // EXIF stripped
        feats[3].exif_camera.clear();
        c.camera.mode = CameraMode::Folder;
        c.camera.mode_explicit = true;
        const CameraSetup s = buildCameras(images, feats, c.camera);
        auto focal = [&](size_t i) { return s.cameras.at(s.ids[i]).focal(); };
        check(s.ids[0] == s.ids[1] && focal(0) == 3700 && focal(2) == 3800 && s.held.count(s.ids[2]) &&
                  !s.held.count(s.ids[0]) && focal(3) == 3000 && s.ids[3] != s.ids[0],
              "each group of the folder takes its own entry, the larger selection winning");
        check(focal(4) > 3600 && focal(4) < 3700 && s.ids[4] != s.ids[0],
              "a folder no entry names keeps its EXIF focal");
        SfmConfig plain;
        check(manifest_apply(m, plain, {}, ci).empty() && plain.finalize(CMD_AUTO).empty() &&
                  stageSignature(c, CMD_MATCH, dir) == stageSignature(plain, CMD_MATCH, dir),
              "the signature is the entries'");
        SfmConfig other = plain;
        other.camera.overrides[0].height = 5610;
        check(stageSignature(other, CMD_MATCH, dir) != stageSignature(plain, CMD_MATCH, dir),
              "... and a selector is part of it");
    }

    std::filesystem::remove_all(dir, ec);
    std::printf("manifest: 2 camera groups, YAML and JSON agree\n");
    std::printf("%s\n", fails == 0 ? "PASS" : "FAIL");
    return fails == 0 ? 0 : 1;
}

int main() { return sfmTestMain(0, nullptr, cmdManifestTest); }
