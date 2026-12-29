// relative_image_path_test -- image names carrying "./" or "../" (images.txt,
// images.bin, transforms.json file_path) must resolve to the same image, and
// to that image's mask, as the plain name does.

#include "data/DatasetParser.h"
#include "data/Json.h"

#include <algorithm>
#include <array>
#include <cstdio>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

int g_failures = 0;

void check(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) g_failures++;
}

template <typename T>
void put(std::string& o, T v) {
    o.append(reinterpret_cast<const char*>(&v), sizeof v);
}

void touch(const fs::path& p) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << "x";
}

void write_colmap(const fs::path& model, const std::vector<std::string>& names,
                  bool text) {
    fs::create_directories(model);
    if (text) {
        std::ofstream(model / "cameras.txt") << "1 PINHOLE 640 480 500 500 320 240\n";
        std::ofstream im(model / "images.txt");
        for (size_t i = 0; i < names.size(); i++)
            im << i + 1 << " 1 0 0 0 " << i << " 0 5 1 " << names[i] << "\n\n";
        return;
    }
    std::string c;
    put<uint64_t>(c, 1);
    put<int32_t>(c, 1); put<int32_t>(c, 1);
    put<uint64_t>(c, 640); put<uint64_t>(c, 480);
    for (double v : {500.0, 500.0, 320.0, 240.0}) put<double>(c, v);
    std::ofstream(model / "cameras.bin", std::ios::binary) << c;
    std::string im;
    put<uint64_t>(im, names.size());
    for (size_t i = 0; i < names.size(); i++) {
        put<int32_t>(im, (int32_t)i + 1);
        for (double v : {1.0, 0.0, 0.0, 0.0, (double)i, 0.0, 5.0}) put<double>(im, v);
        put<int32_t>(im, 1);
        im += names[i];
        im.push_back('\0');
        put<uint64_t>(im, 0);
    }
    std::ofstream(model / "images.bin", std::ios::binary) << im;
}

void write_nerfstudio(const fs::path& dir, const std::vector<std::string>& names) {
    std::ofstream j(dir / "transforms.json");
    j << "{\"camera_model\": \"PINHOLE\", \"w\": 640, \"h\": 480,"
         " \"fl_x\": 500, \"fl_y\": 500, \"cx\": 320, \"cy\": 240, \"frames\": [";
    for (size_t i = 0; i < names.size(); i++) {
        std::string escaped;
        for (char ch : names[i]) {
            if (ch == '\\') escaped += '\\';
            escaped += ch;
        }
        j << (i ? "," : "") << "{\"file_path\": \"" << escaped
          << "\", \"transform_matrix\": [[1,0,0," << i
          << "],[0,1,0,0],[0,0,1,0],[0,0,0,1]]}";
    }
    j << "]}";
}

// Every frame must land on images/<stem>.png with masks/<stem>.png beside it.
void expect(const ParsedDataset& ds, const fs::path& root,
            const std::vector<std::string>& stems, const std::string& label) {
    check(ds.num_cameras == (int64_t)stems.size(), label + ": frame count");
    if (ds.num_cameras != (int64_t)stems.size()) return;
    check(ds.mask_filenames.size() == stems.size(), label + ": masks found");
    for (size_t i = 0; i < stems.size(); i++) {
        const fs::path img = root / "images" / (stems[i] + ".png");
        const fs::path mask = root / "masks" / (stems[i] + ".png");
        check(fs::path(ds.image_filenames[i]) == img,
              label + ": image " + ds.image_filenames[i]);
        if (i < ds.mask_filenames.size())
            check(fs::path(ds.mask_filenames[i]) == mask,
                  label + ": mask " + ds.mask_filenames[i]);
    }
}

void test_nerfstudio_aux_maps(const fs::path& root, const fs::path& example,
                             const DatasetParserConfig& cfg) {
    const struct {
        const char* image;
        std::array<const char*, 3> maps;
    } frames[] = {
        {"frame_01.png", {"aux/subject.png", "aux/z-first.png", "aux/normals-first.png"}},
        {"frame_02.png", {"masks/frame_02.png", "depths/frame_02.png", "normals/frame_02.png"}},
        {"frame_03.png", {"masks/frame_03.png", "aux/z-third.png", "normals/frame_03.png"}},
    };
    const char* dirs[] = {"masks", "depths", "normals"};
    for (const auto& frame : frames) {
        touch(root / "images" / frame.image);
        for (const char* dir : dirs) touch(root / dir / frame.image);
        for (const char* map : frame.maps) touch(root / map);
    }

    const fs::path transforms = root / "transforms.json";
    if (!example.empty()) {
        fs::copy_file(example, transforms);
    } else {
        std::ofstream(transforms) << R"json({
  "camera_model": "PINHOLE", "w": 640, "h": 480,
  "fl_x": 500, "fl_y": 500, "cx": 320, "cy": 240,
  "frames": [
    {"file_path": "images/frame_01.png", "mask_path": "aux/subject.png",
     "depth_file_path": "aux/z-first.png", "normal_file_path": "aux/normals-first.png",
     "transform_matrix": [[1,0,0,0],[0,1,0,0],[0,0,1,0],[0,0,0,1]]},
    {"file_path": "images/frame_02.png",
     "transform_matrix": [[1,0,0,1],[0,1,0,0],[0,0,1,0],[0,0,0,1]]},
    {"file_path": "images/frame_03.png", "depth_file_path": "aux/z-third.png",
     "transform_matrix": [[1,0,0,2],[0,1,0,0],[0,0,1,0],[0,0,0,1]]}
  ]
})json";
    }

    const auto ds = parse_nerfstudio_dataset(root.string(), cfg);
    check(ds.image_filenames.size() == std::size(frames), "Nerfstudio aux maps: frame count");
    const std::array maps = {&ds.mask_filenames, &ds.depth_filenames, &ds.normal_filenames};
    for (const auto& frame : frames) {
        const fs::path image = root / "images" / frame.image;
        const auto it = std::find_if(ds.image_filenames.begin(), ds.image_filenames.end(),
                                     [&](const auto& path) { return fs::path(path) == image; });
        const std::string label = std::string("Nerfstudio aux maps: ") + frame.image;
        if (it == ds.image_filenames.end()) {
            check(false, label + " missing");
            continue;
        }
        const size_t i = it - ds.image_filenames.begin();
        for (size_t m = 0; m < maps.size(); ++m) {
            const fs::path selected = i < maps[m]->size() ? maps[m]->at(i) : "";
            const auto shown = selected.empty() ? "<none>"
                : selected.lexically_relative(root).generic_string();
            check(selected == root / frame.maps[m],
                  label + " " + dirs[m] + " selected " + shown);
        }
    }
}

void write_photo(const fs::path& path) {
    fs::create_directories(path.parent_path());
    std::ofstream(path, std::ios::binary).write("P6\n1 1\n255\n\x12\x34\x56", 14);
}

void write_metashape(const fs::path& root) {
    fs::create_directories(root);
    std::ofstream xml(root / "cameras.xml");
    xml << R"(<document version="2.0.0"><chunk><sensors>
        <sensor id="0" type="frame"><resolution width="640" height="480"/>
        <calibration class="adjusted"><f>500</f></calibration></sensor>
        </sensors><cameras>)";
    int i = 0;
    for (const char* label : {"shot", "twin", "z-missing"}) {
        xml << "<camera id=\"" << i << "\" sensor_id=\"0\" label=\"" << label
            << "\"><transform>1 0 0 " << i << " 0 1 0 0 0 0 1 0 0 0 0 1"
            << "</transform></camera>";
        ++i;
    }
    xml << "</cameras></chunk></document>";
}

void expect_poses(const ParsedDataset& ds, const fs::path& root,
                  std::initializer_list<const char*> names, float yz,
                  const std::string& label) {
    const bool count_ok = ds.num_cameras == (int64_t)names.size() &&
                          ds.image_filenames.size() == names.size() &&
                          ds.c2w.size() == names.size() * 12;
    check(count_ok, label + ": pose count");
    if (!count_ok) return;
    size_t i = 0;
    for (const char* name : names) {
        const std::array<float, 12> expected = {
            1, 0, 0, float(i), 0, yz, 0, 0, 0, 0, yz, 0};
        check(fs::path(ds.image_filenames[i]) == root / name, label + ": " + name);
        check(std::equal(expected.begin(), expected.end(), ds.c2w.begin() + i * 12),
              label + ": transform for " + name);
        ++i;
    }
}

void expect_missing_photos(ParsedDataset (*parse)(const std::string&, const DatasetParserConfig&),
                           const fs::path& root, const char* error, const std::string& label) {
    bool rejected = false;
    try {
        parse(root.string(), DatasetParserConfig{});
    } catch (const std::runtime_error& e) {
        rejected = std::string(e.what()).find(error) != std::string::npos;
    }
    check(rejected, label + ": strict mode rejects missing photos");
}

void test_nerfstudio_poses(const fs::path& root) {
    fs::create_directories(root);
    const std::initializer_list<const char*> names = {
        "images/a.ppm", "images/b.webp", "images/c.png"};
    write_nerfstudio(root, std::vector<std::string>(names.begin(), names.end()));
    expect_missing_photos(parse_nerfstudio_dataset, root, "no usable frames", "Nerfstudio");

    DatasetParserConfig pose_only;
    pose_only.require_image_files = false;
    const auto no_photos = parse_nerfstudio_dataset(root.string(), pose_only);
    expect_poses(no_photos, root, names, 1, "Nerfstudio without photos");

    write_photo(root / "images/a.ppm");
    const auto some_photos = parse_nerfstudio_dataset(root.string(), pose_only);
    expect_poses(some_photos, root, names, 1, "Nerfstudio with some photos");
    check(no_photos.c2w == some_photos.c2w, "Nerfstudio poses unchanged by photos");
    expect_poses(parse_nerfstudio_dataset(root.string(), DatasetParserConfig{}),
                 root, {"images/a.ppm"}, 1, "Nerfstudio strict");
}

void write_photo_table(const fs::path& root, const char* first, const char* second) {
    std::ofstream(root / "survey.psx") << R"(<document path="survey.files/project.zip"/>)";
    fs::create_directories(root / "survey.files");
    std::ofstream(root / "survey.files/photos.xml") << "<frame><cameras>"
        "<camera camera_id=\"0\"><photo path=\"" << first << "\"/></camera>"
        "<camera camera_id=\"1\"><photo path=\"" << second << "\"/></camera>"
        "</cameras></frame>";
}

void test_metashape_poses(const fs::path& root) {
    write_metashape(root);
    expect_missing_photos(parse_metashape_dataset, root, "image directory", "Metashape");

    DatasetParserConfig pose_only;
    pose_only.require_image_files = false;
    const auto no_photos = parse_metashape_dataset(root.string(), pose_only);
    expect_poses(no_photos, root, {"shot", "twin", "z-missing"}, -1,
                 "Metashape without photos");

    DatasetParserConfig geometry;
    geometry.require_resolved_metashape_photo = true;

    write_photo(root / "images/notshot.ppm");
    expect_poses(parse_metashape_dataset(root.string(), pose_only),
                 root, {"shot", "twin", "z-missing"}, -1, "Metashape with unrelated photo");
    std::ofstream(root / "images/shot.xml") << "<photo_metadata/>";
    expect_poses(parse_metashape_dataset(root.string(), pose_only),
                 root, {"shot", "twin", "z-missing"}, -1, "Metashape with metadata sidecar");
    fs::remove(root / "images/shot.xml");
    fs::remove(root / "images/notshot.ppm");
    write_photo(root / "images/shot.ppm");
    write_photo(root / "images/left/twin.ppm");
    write_photo(root / "images/right/twin.ppm");
    const auto some_photos = parse_metashape_dataset(root.string(), pose_only);
    expect_poses(some_photos, root, {"images/shot.ppm", "twin", "z-missing"}, -1,
                 "Metashape with some photos");
    check(no_photos.c2w == some_photos.c2w, "Metashape poses unchanged by photos");
    expect_poses(parse_metashape_dataset(root.string(), DatasetParserConfig{}),
                 root, {"images/shot.ppm"}, -1, "Metashape strict");

    expect_poses(parse_metashape_dataset(root.string(), geometry),
                 root, {"images/shot.ppm"}, -1, "Metashape geometry with labels");

    write_photo_table(root, "source/shot.ppm", R"(source\archive\..\twin.ppm)");
    const auto with_table = parse_metashape_dataset(root.string(), pose_only);
    expect_poses(with_table, root, {"images/shot.ppm", "source/twin.ppm", "z-missing"}, -1,
                 "Metashape with photo table and some photos");
    expect_poses(parse_metashape_dataset(root.string(), DatasetParserConfig{}),
                 root, {"images/shot.ppm"}, -1, "Metashape with photo table strict");

    fs::remove_all(root / "images");
    expect_poses(parse_metashape_dataset(root.string(), pose_only),
                 root, {"source/shot.ppm", "source/twin.ppm", "z-missing"}, -1,
                 "Metashape with photo table without photos");
    const auto meta = metashape_meta(root.string(), pose_only);
    check(meta.find("frames")->arr[1].find("file_path")->as_string() == "source/twin.ppm",
          "Metashape emits portable normalized photo paths");
    write_photo(root / "images/notshot.ppm");
    expect_poses(parse_metashape_dataset(root.string(), pose_only),
                 root, {"source/shot.ppm", "source/twin.ppm", "z-missing"}, -1,
                 "Metashape with photo table and unrelated photo");

    write_photo_table(root, R"(images\left\rig.ppm)", R"(images\right\rig.ppm)");
    write_photo(root / "images/left/rig.ppm");
    expect_poses(parse_metashape_dataset(root.string(), pose_only),
                 root, {"images/left/rig.ppm", "images/right/rig.ppm", "z-missing"}, -1,
                 "Metashape preserves distinct declarations when only one photo exists");

    expect_poses(parse_metashape_dataset(root.string(), geometry),
                 root, {"images/left/rig.ppm"}, -1, "Metashape geometry keeps the surviving rig view");

    write_photo_table(root, R"(old\archive\..\left\rig.ppm)", "old/right/./rig.ppm");
    expect_poses(parse_metashape_dataset(root.string(), pose_only),
                 root, {"images/left/rig.ppm", "old/right/rig.ppm", "z-missing"}, -1,
                 "Metashape relocated rig with just the left photo");
    write_photo(root / "images/right/rig.ppm");
    expect_poses(parse_metashape_dataset(root.string(), pose_only),
                 root, {"images/left/rig.ppm", "images/right/rig.ppm", "z-missing"}, -1,
                 "Metashape relocated rig with both photos");
    geometry.image_names = {"right/rig.ppm"};
    const auto selected = parse_metashape_dataset(root.string(), geometry);
    check(selected.num_cameras == 1 && selected.c2w[3] == 1 &&
          fs::path(selected.image_filenames[0]) == root / "images/right/rig.ppm",
          "Metashape selection preserves the named camera for a shared basename");

    fs::remove_all(root / "images");
    write_photo(root / "images/rig.ppm");
    expect_poses(parse_metashape_dataset(root.string(), pose_only),
                 root, {"old/left/rig.ppm", "old/right/rig.ppm", "z-missing"}, -1,
                 "Metashape relocated rig with only an ambiguous basename");

    write_photo_table(root, R"(old\archive\..\left\rig.ppm)", "old/left/./rig.ppm");
    write_photo(root / "images/left/rig.ppm");
    const auto same = parse_metashape_dataset(root.string(), pose_only);
    check(same.num_cameras == 3 && same.image_filenames.size() == 3 &&
              fs::path(same.image_filenames[0]) == root / "images/left/rig.ppm" &&
              fs::path(same.image_filenames[1]) == root / "images/left/rig.ppm",
          "Metashape identical normalized declarations resolve to the same photo");
    check(same.c2w.size() == 36 && same.c2w[27] == 2 &&
              ((same.c2w[3] == 0 && same.c2w[15] == 1) ||
               (same.c2w[3] == 1 && same.c2w[15] == 0)),
          "Metashape identical declarations keep both original poses");

    write_photo_table(root, "images/left/rig.ppm", "old/left/rig.ppm");
    write_photo(root / "images/archive/images/left/rig.ppm");
    expect_poses(parse_metashape_dataset(root.string(), pose_only),
                 root, {"images/left/rig.ppm", "old/left/rig.ppm", "z-missing"}, -1,
                 "Metashape exact discovery wins over suffix ties");

    fs::remove(root / "images/archive/images/left/rig.ppm");
    write_photo_table(root, "old/left/rig.ppm", "other/left/rig.ppm");
    expect_poses(parse_metashape_dataset(root.string(), pose_only),
                 root, {"old/left/rig.ppm", "other/left/rig.ppm", "z-missing"}, -1,
                 "Metashape rejects a suffix claimed by distinct declarations");

    const fs::path original = fs::absolute(root / "images/left/rig.ppm").lexically_normal();
    const fs::path backup = root / "images/archive" / root.filename() / "images/left/rig.ppm";
    write_photo_table(root, original.generic_string().c_str(), "old/right/unused.ppm");
    write_photo(backup);
    expect_poses(parse_metashape_dataset(root.string(), pose_only),
                 root, {"images/left/rig.ppm", "old/right/unused.ppm", "z-missing"}, -1,
                 "Metashape absolute declaration prefers the original over a longer suffix");
    fs::remove_all(root / "images");
    const auto missing_absolute = parse_metashape_dataset(root.string(), pose_only);
    check(missing_absolute.num_cameras == 3 && missing_absolute.image_filenames.size() == 3 &&
              fs::path(missing_absolute.image_filenames[0]) == original &&
              missing_absolute.c2w.size() == 36 && missing_absolute.c2w[3] == 0,
          "Metashape preserves a missing absolute declaration and its pose");
}

}  // namespace

int main(int argc, char** argv) {
    if (argc > 2) {
        std::fprintf(stderr, "Usage: relative_image_path_test [example-transforms.json]\n");
        return 2;
    }
    const fs::path base = fs::temp_directory_path() / "ss_relative_image_path_test";
    std::error_code ec;
    fs::remove_all(base, ec);

    const std::vector<std::string> stems = {"a", "b", "c", "d"};
    // Relative to images/, the way COLMAP writes names, then relative to the
    // dataset root, the way some exporters do.
    std::vector<std::vector<std::string>> colmap_names = {
        {"a.png", "./b.png", "../images/c.png", "x/../d.png"},
        {"images/a.png", "./images/b.png", "images/./c.png", "images/x/../d.png"},
    };
    std::vector<std::vector<std::string>> nerfstudio_names = {
        {"images/a.png", "./images/b.png", "../nerfstudio0/images/c.png",
         "images/x/../d.png"},
    };
#ifdef _WIN32
    // A separator there, and only there; elsewhere it is part of the name.
    colmap_names.push_back({"a.png", ".\\b.png", "..\\images\\c.png", "x\\..\\d.png"});
    colmap_names.push_back({"images\\a.png", ".\\images\\b.png", "images\\.\\c.png",
                            "images\\x\\..\\d.png"});
    nerfstudio_names.push_back({"images\\a.png", ".\\images\\b.png",
                                "..\\nerfstudio1\\images\\c.png",
                                "images\\x\\..\\d.png"});
#endif

    DatasetParserConfig cfg;
    int run = 0;
    for (bool text : {true, false}) {
        for (const auto& names : colmap_names) {
            const fs::path root = base / ("colmap" + std::to_string(run++));
            for (const auto& s : stems) {
                touch(root / "images" / (s + ".png"));
                touch(root / "masks" / (s + ".png"));
            }
            write_colmap(root / "sparse" / "0", names, text);
            const std::string label =
                std::string(text ? "images.txt " : "images.bin ") + names[1];
            try {
                expect(parse_colmap_dataset(root.string(), cfg), root,
                       stems, label);
            } catch (const std::exception& e) {
                check(false, label + ": " + e.what());
            }
        }
    }

    for (bool text : {true, false}) {
        const fs::path root = base / (text ? "selected_text" : "selected_binary");
        const std::vector<std::string> names = {"left/one.png", u8"right/雪 one.png", "right/one.png"};
        for (const auto& name : names) touch(root / "images" / fs::u8path(name));
        write_colmap(root / "sparse/0", names, text);
        DatasetParserConfig selection = cfg;
        selection.image_names = {names[1], names[2]};
        for (bool sibling_present : {true, false}) {
            if (!sibling_present) fs::remove(root / "images" / names[0]);
            const auto ds = parse_colmap_dataset(root.string(), selection);
            check(ds.num_cameras == 2 && ds.c2w[3] == -2 && ds.c2w[15] == -1 &&
                  fs::path(ds.image_filenames[0]) == root / "images" / names[2] &&
                  fs::path(ds.image_filenames[1]) == root / "images" / fs::u8path(names[1]),
                  "COLMAP selection keeps exact nested names, poses and order with or without sibling files");
        }
    }

    {
        const fs::path root = base / "colmap_components";
        const std::vector<std::string> names = {"room one.png", "room_two.png"};
        const std::vector<std::string> expected_stems = {"room one", "room_two"};
        for (const auto& stem : expected_stems) {
            touch(root / "images" / (stem + ".png"));
            touch(root / "masks" / (stem + ".png"));
        }
        write_colmap(root / "sparse/0", names, false);
        write_colmap(root / "sparse/1", names, true);
        DatasetParserConfig component = cfg;
        component.recon_dir = "sparse/0";
        const auto binary = parse_colmap_dataset(root.string(), component);
        component.recon_dir = "sparse/1";
        const auto text = parse_colmap_dataset(root.string(), component);
        expect(binary, root, expected_stems, "binary component");
        expect(text, root, expected_stems, "text component");
        check(text.image_filenames == binary.image_filenames && text.c2w == binary.c2w,
              "selected text and binary components import the same paths and poses");
    }

    for (size_t k = 0; k < nerfstudio_names.size(); k++) {
        const fs::path root = base / ("nerfstudio" + std::to_string(k));
        for (const auto& s : stems) {
            touch(root / "images" / (s + ".png"));
            touch(root / "masks" / (s + ".png"));
        }
        write_nerfstudio(root, nerfstudio_names[k]);
        const std::string label = "transforms.json " + nerfstudio_names[k][1];
        try {
            expect(parse_nerfstudio_dataset(root.string(), cfg), root,
                   stems, label);
        } catch (const std::exception& e) {
            check(false, label + ": " + e.what());
        }
    }

    try {
        test_nerfstudio_aux_maps(base / "nerfstudio_aux_maps", argc == 2 ? argv[1] : "", cfg);
    } catch (const std::exception& e) {
        check(false, std::string("Nerfstudio aux maps: ") + e.what());
    }
    try {
        test_nerfstudio_poses(base / "nerfstudio_poses");
    } catch (const std::exception& e) {
        check(false, std::string("Nerfstudio poses: ") + e.what());
    }
    try {
        test_metashape_poses(base / "metashape_poses");
    } catch (const std::exception& e) {
        check(false, std::string("Metashape poses: ") + e.what());
    }

    // RealityScan's three mask exports, and an image name that is a prefix of another's.
    {
        const fs::path md = base / "realityscan_masks" / "masks";
        fs::create_directories(md / "cam0");
        touch(md / "00000.jpg.mask.png");
        touch(md / "00001.mask.png");
        touch(md / "00002.jpg_00096.mask.png");
        touch(md / "cam0" / "00004.jpg_00097.mask.png");
        touch(md / "IMG_7_2_mask.png");
        auto find = [&](const char* rel) {
            return fs::path(dsparse::find_aux_file(md.string(), rel, "mask"));
        };
        check(find("00000.jpg") == md / "00000.jpg.mask.png", "RealityScan <image>.mask.png");
        check(find("00001.jpg") == md / "00001.mask.png", "RealityScan <stem>.mask.png");
        check(find("00002.jpg") == md / "00002.jpg_00096.mask.png",
              "RealityScan <image>_<index>.mask.png");
        check(find("cam0/00004.jpg") == md / "cam0" / "00004.jpg_00097.mask.png",
              "RealityScan indexed mask in a sub-folder");
        check(find("00003.jpg").empty(), "an image without a mask finds none");
        check(find("IMG_7.jpg").empty(), "IMG_7.jpg does not take IMG_7_2's mask");
    }

    fs::remove_all(base, ec);
    std::printf("%s\n", g_failures ? "FAILED" : "all passed");
    return g_failures ? 1 : 0;
}
