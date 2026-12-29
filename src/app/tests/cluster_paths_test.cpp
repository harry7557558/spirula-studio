#include "app/cluster/Streaming.h"
#include "core/HashLedger.h"
#include "data/DatasetParser.h"
#include "data/LabelField.h"
#include "data/RoiDocument.h"
#include "external/miniz.h"
#include "external/stb_image_write.h"

#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace spirula::cluster;

namespace {

void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

template<class Operation>
void refused(Operation operation, const char* message) {
    try { operation(); }
    catch (const std::exception& e) {
        const std::string diagnostic = e.what();
        if (diagnostic.find("manifest") != diagnostic.npos ||
            diagnostic.find("cluster path") != diagnostic.npos ||
            diagnostic.find("dataset path") != diagnostic.npos ||
            diagnostic.find("unsafe path component") != diagnostic.npos ||
            diagnostic.find("path must be relative UTF-8") != diagnostic.npos) return;
        throw std::runtime_error(std::string(message) + ": unexpected error: " + diagnostic);
    }
    throw std::runtime_error(message);
}

struct Scratch {
    fs::path root = spirula::reserve_file_directory(fs::temp_directory_path() / "spirula-cluster-paths");
    ~Scratch() {
        std::error_code ec;
        fs::remove_all(root, ec);
    }
};

void write(const fs::path& file, const std::string& data) {
    fs::create_directories(file.parent_path());
    std::ofstream out(file, std::ios::binary);
    out << data;
    out.close();
    require(bool(out), "failed writing metadata");
}

void photo(const fs::path& file, unsigned char value) {
    fs::create_directories(file.parent_path());
    const std::vector<unsigned char> pixels(16 * 12 * 3, value);
    require(stbi_write_png(file.string().c_str(), 16, 12, 3, pixels.data(), 16 * 3) != 0,
            "failed writing photo");
}

void metashape(const fs::path& root, const std::string& first = "left/shot") {
    write(root / "cameras.xml", R"(<document><chunk><sensors>
        <sensor id="0" type="frame"><resolution width="16" height="12"/>
        <calibration class="adjusted"><f>12</f></calibration></sensor></sensors><cameras>
        <camera id="0" sensor_id="0" label=")" + first + R"(">
        <transform>1 0 0 0 0 1 0 0 0 0 1 0 0 0 0 1</transform></camera>
        <camera id="1" sensor_id="0" label="right/shot.png">
        <transform>1 0 0 1 0 1 0 0 0 0 1 0 0 0 0 1</transform></camera>
        </cameras></chunk></document>)");
}

void psx_table(const fs::path& root, const std::string& first = "images/left/shot.png") {
    metashape(root, "shot");
    write(root / "survey.psx", R"(<document path="{projectname}.files/project.zip"/>)");
    const auto archives = root / "survey.files";
    fs::create_directories(archives);
    const auto save_zip = [](const fs::path& path, const std::string& xml) {
        mz_zip_archive zip{};
        require(mz_zip_writer_init_file(&zip, path.string().c_str(), 0) != 0, "cannot open fixture archive");
        const bool saved = mz_zip_writer_add_mem(&zip, "doc.xml", xml.data(), xml.size(), 0) &&
                           mz_zip_writer_finalize_archive(&zip);
        mz_zip_writer_end(&zip);
        require(saved, "cannot write fixture archive");
    };
    save_zip(archives / "project.zip", R"(<project/>)");
    const auto frame = archives / "0/0";
    fs::create_directories(frame);
    save_zip(frame / "frame.zip", R"(<frame><cameras><camera camera_id="0"><photo path=")" + first +
             R"("/></camera><camera camera_id="1"><photo path="images/right/shot.png"/></camera></cameras></frame>)");
}

void colmap(const fs::path& root, const std::string& first = "left/shot.png") {
    write(root / "sparse/3/cameras.txt", "1 PINHOLE 16 12 12 12 8 6\n");
    write(root / "sparse/3/images.txt", "1 1 0 0 0 0 0 5 1 " + first +
          "\n\n2 1 0 0 0 1 0 5 1 images/right/shot.png\n\n");
}

void transforms(const fs::path& root, const std::string& first = "images/left/shot.png",
                const std::string& aux = "", const std::string& seed = "") {
    write(root / "transforms.json", "{" + seed + R"("camera_model":"PINHOLE","w":16,"h":12,
        "fl_x":12,"fl_y":12,"cx":8,"cy":6,"frames":[{"file_path":")" + first + "\"," + aux +
        R"("transform_matrix":[[1,0,0,0],[0,1,0,0],[0,0,1,0]]},
        {"file_path":"images/right/shot.png","transform_matrix":[[1,0,0,1],[0,1,0,0],[0,0,1,0]]}]})");
}

void images(const fs::path& root) {
    photo(root / "images/left/shot.png", 97);
    photo(root / "images/right/shot.png", 97);  // Same digest, distinct paths and masks.
    photo(root / "masks/left/shot.png_00007.mask.png", 64);
    photo(root / "masks/right/shot.png_00009.mask.png", 128);
    photo(root / "depths/left/shot.png", 32);
    photo(root / "normals/right/shot.png", 80);
}

std::unique_ptr<spirula::stream_input::Input> stage(const fs::path& root) {
    spirula::HashLedger hashes(root.parent_path() / "hashes");
    auto manifest = build_manifest(root, hashes);
    auto facts = probe_training_files(root, manifest);
    for (const auto& entry : manifest) {
        if (entry.role == FileRole::View) fs::remove(root / entry.path);
    }
    for (const auto* dir : {"images", "masks", "depths", "normals"}) {
        if (!fs::exists(root / dir)) continue;
        for (const auto& file : fs::recursive_directory_iterator(root / dir))
            require(!file.is_regular_file(), "a view was classified as startup");
        fs::remove_all(root / dir);
    }
    return stream_dataset(root, std::move(manifest), std::move(facts), [](const ManifestEntry&) {
        throw std::runtime_error("parser requested a view download");
    });
}

void parity(const fs::path& root, const std::string& format) {
    images(root);
    if (format == "metashape") metashape(root);
    if (format == "psx-table") psx_table(root);
    if (format == "colmap") colmap(root);
    if (format == "nerfstudio") transforms(root, "./images/left/shot.png",
        R"("mask_path":"masks/left/shot.png_00007.mask.png","depth_file_path":"depths/left/shot.png",)");
    DatasetParserConfig cfg;
    cfg.probe_image_size = probe_image_size;
    const auto local = parse_dataset(root.string(), cfg, "");
    require(local.num_cameras == 2 && local.mask_filenames.size() == 2 &&
            fs::path(local.mask_filenames[0]) == root / "masks/left/shot.png_00007.mask.png" &&
            fs::path(local.mask_filenames[1]) == root / "masks/right/shot.png_00009.mask.png",
            "ordinary parse lost an indexed mask or confused duplicate basenames");
    auto input = stage(root);
    // Unlisted disk state must not win discovery or change format detection.
    if (format != "nerfstudio") write(root / "transforms.json", "{}");
    photo(root / "masks/left/shot.png", 255);
    write(root / (format == "colmap" ? "sparse/3/gauge.txt" : "gauge.txt"), "oriented 1\n");
    spirula::stream_input::Scope scope(*input);
    const auto remote = parse_dataset(root.string(), cfg, "");
    require(remote.image_filenames == local.image_filenames && remote.mask_filenames == local.mask_filenames &&
            remote.depth_filenames == local.depth_filenames && remote.normal_filenames == local.normal_filenames &&
            remote.widths == local.widths && remote.heights == local.heights && remote.intrins == local.intrins &&
            remote.c2w == local.c2w && remote.gauge_oriented == local.gauge_oriented,
            "streamed parse differs from ordinary parse");
    require(!fs::exists(root / "images"), "parsing staged the missing photos");
}

template<class Setup>
void reject_dataset(const fs::path& root, Setup setup, const char* message) {
    images(root);
    setup();
    auto input = stage(root);
    photo(root / "images/unlisted.png", 80);
    write(root / "unlisted.ply", "ply\nformat ascii 1.0\nelement vertex 0\nproperty float x\n"
          "property float y\nproperty float z\nend_header\n");
    spirula::stream_input::Scope scope(*input);
    refused([&] { parse_dataset(root.string(), {}, ""); }, message);
}

void roi(const fs::path& root) {
    const auto folder = root / "roi";
    auto region = [](const std::string& file) {
        return R"({"type":"union","children":[{"type":"label","label":1,"file":")" + file + R"("}]})";
    };
    write(folder / "a.json", region("field.bin"));
    write(folder / "b.json", region("missing.bin"));
    write(folder / "c.json", region("../roi/field.bin"));
    const float xyz[] = {0, 0, 0};
    const int32_t labels[] = {1};
    spirula::LabelField::build(xyz, labels, nullptr, 1).write_file((folder / "field.bin").string());
    auto input = stage(root);
    fs::copy_file(folder / "field.bin", folder / "missing.bin");
    write(folder / "0.json", "{}");
    spirula::stream_input::Scope scope(*input);
    auto read = [&](const char* name) {
        return spirula::read_roi_choice(spirula::resolve_roi_setting(name, root.string()));
    };
    const double origin[] = {0, 0, 0};
    const auto automatic = read("");
    require(automatic && automatic->contains(origin) && read("a")->contains(origin),
            "manifest ROI discovery or nested label resolution failed");
    for (const char* name : {"0", "b", "c", "../roi/a.json"})
        refused([&] { read(name); }, "undeclared or traversing ROI reference accepted");
}

}  // namespace

int main() {
    try {
        Scratch scratch;
        for (const char* format : {"metashape", "psx-table", "colmap", "nerfstudio"})
            parity(scratch.root / format, format);
        roi(scratch.root / "regions");
        int n = 0;
        auto reject = [&](auto setup, const char* message) {
            const auto root = scratch.root / std::to_string(++n);
            reject_dataset(root, [&] { setup(root); }, message);
        };
        for (const char* path : {"images/unlisted.png", "images/../images/left/shot.png", "../outside.png",
                                 "C:/outside.png", "/outside.png", R"(images\\..\\images\\left\\shot.png)"}) {
            reject([&](auto root) { transforms(root, path); }, "unsafe transforms.json photo accepted");
            reject([&](auto root) { colmap(root, path); metashape(root); },
                   "unsafe COLMAP photo accepted or bypassed through auto-detection");
        }
        for (const char* key : {"mask_path", "depth_file_path", "normal_file_path"})
            reject([&](auto root) { transforms(root, "images/left/shot.png",
                std::string("\"") + key + "\":\"images/unlisted.png\","); }, "undeclared auxiliary accepted");
        reject([](auto root) { transforms(root, "images/left/shot.png", "", R"("ply_file_path":"unlisted.ply",)"); },
               "undeclared seed cloud accepted");
        reject([](auto root) { metashape(root, "../left/shot"); }, "traversing camera label accepted");
        reject([](auto root) { metashape(root, "left/shot-missing"); }, "fuzzy undeclared label accepted");
        reject([](auto root) { psx_table(root, "elsewhere/left/shot.png"); }, "undeclared PSX photo accepted");
        reject([](auto root) { psx_table(root, "/images/left/shot.png"); }, "absolute PSX photo accepted");
        reject([](auto root) {
            metashape(root);
            write(root / "survey.psx", R"(<document path="../survey.files/project.zip"/>)");
        }, "escaping Metashape archive accepted");
        std::cout << "Streamed dataset parser parity and path confinement passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
