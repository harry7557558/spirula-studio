// mesh_save_test -- which files a save from the mesh editor changes.

#include "app/gui/edit/MeshDoc.h"
#include "mesh/MeshImport.h"

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using meshing::MeshColorMode;

namespace {

constexpr int kPly = 0, kObj = 1, kGltf = 2, kGlb = 3;

int g_fail = 0;

void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    if (!ok) g_fail++;
}

std::string bytes_of(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

meshing::MeshData load(const fs::path& path) {
    meshing::MeshData m;
    std::string error;
    if (!meshing::read_mesh(path.string(), m, error)) throw std::runtime_error(error);
    return m;
}

void write(const fs::path& base, const char* fmt, MeshColorMode mode, int grey = 128) {
    meshing::MeshData m;
    m.V = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    m.F = {{0, 2, 1}, {0, 1, 3}, {0, 3, 2}, {1, 2, 3}};
    if (mode == MeshColorMode::Texture) {
        m.UV = {{0, 0}, {1, 0}, {0, 1}, {1, 1}};
        m.tex_width = m.tex_height = 2;
        m.texture.assign(2 * 2 * 3, (unsigned char)grey);
    }
    meshing::write_mesh(m, mode, meshing::parse_one_mesh_format(fmt), base.string(), false);
}

gui::MeshDoc open(const fs::path& path) {
    return {load(path), path.string(), nullptr, nullptr};
}

// Deletes the last vertex, and with it three of the four faces.
void cut(gui::MeshDoc& doc) {
    std::vector<uint8_t> selection((size_t)doc.count(), 0);
    selection.back() = 255;
    doc.set_selection(selection);
    doc.run(gui::make_hide_op(doc, false));
}

bool refuses(gui::MeshDoc& doc, int target, const fs::path& path) {
    try {
        doc.save(target, path.string(), nullptr);
    } catch (const std::exception&) {
        return true;
    }
    return false;
}

// A run's outputs: the ply that is opened, and a textured obj and glb beside it.
struct Run {
    fs::path ply, obj, mtl, png, glb;
    explicit Run(const fs::path& dir)
        : ply(dir / "m.ply"), obj(dir / "m.obj"), mtl(dir / "m.mtl"), png(dir / "m.png"), glb(dir / "m.glb") {
        fs::create_directories(dir);
        write(dir / "m", "ply", MeshColorMode::None);
        write(dir / "m", "obj", MeshColorMode::Texture);
        write(dir / "m", "glb", MeshColorMode::Texture);
    }
    std::vector<std::string> all() const { return {ply.string(), obj.string(), glb.string()}; }
    std::string siblings() const { return bytes_of(obj) + bytes_of(mtl) + bytes_of(png) + bytes_of(glb); }
};

void test_copy(const fs::path& dir) {
    const Run run(dir);
    auto doc = open(run.ply);
    doc.set_siblings(run.all());
    cut(doc);
    const std::string siblings = run.siblings(), source = bytes_of(run.ply);
    doc.set_linked(true);
    doc.save(kPly, (dir / "copy.ply").string(), nullptr);
    check(load(dir / "copy.ply").F.size() == 1, "a copy holds the edit");
    check(run.siblings() == siblings && bytes_of(run.ply) == source, "a copy changes no other file");
    check(refuses(doc, kGlb, run.glb) && run.siblings() == siblings && bytes_of(run.ply) == source,
          "a copy cannot replace a linked output");
    check(refuses(doc, kGlb, dir / "." / run.glb.filename()) && run.siblings() == siblings,
          "an alternate path to a linked output is also refused");
    check(refuses(doc, kGlb, dir / "m") && run.siblings() == siblings,
          "the generated file name cannot replace a linked output");
}

void test_in_place(const fs::path& dir) {
    const Run run(dir);
    auto doc = open(run.ply);
    doc.set_siblings(run.all());
    spirula::Sim3 move;
    move.t[0] = 2.0;
    doc.set_placement(move);
    const std::string siblings = run.siblings();
    doc.save(kPly, run.ply.string(), nullptr);
    check(run.siblings() == siblings, "a save changes this file only unless asked for all");

    cut(doc);
    doc.set_linked(true);
    doc.save(kPly, run.ply.string(), nullptr);
    const std::string first = run.siblings();
    check(load(run.obj).F.size() == 1 && load(run.glb).F.size() == 1, "all files: the cut reaches them");
    doc.save(kPly, run.ply.string(), nullptr);
    check(run.siblings() == first, "a second save does not move the siblings again");
    doc.undo();
    doc.save(kPly, run.ply.string(), nullptr);
    check(load(run.obj).F.size() == 4 && load(run.glb).F.size() == 4, "undo and save restores their faces");
}

const std::string kTwoMaterials =
    "v 0 0 0\nv 1 0 0\nv 0 1 0\nv 0 0 1\nusemtl a\nf 1 2 3\nusemtl b\nf 1 2 4\n";

void test_materials(const fs::path& dir) {
    fs::create_directories(dir);
    const fs::path obj = dir / "two.obj";
    std::ofstream(obj, std::ios::binary) << kTwoMaterials;
    auto doc = open(obj);
    check(doc.default_save_path(kObj).empty(), "two materials: nothing to save over");
    cut(doc);
    check(refuses(doc, kObj, obj) && bytes_of(obj) == kTwoMaterials, "two materials: saving over is refused");

    const Run run(dir / "sibling");
    std::ofstream(run.obj, std::ios::binary) << kTwoMaterials;
    auto primary = open(run.ply);
    primary.set_siblings(run.all());
    cut(primary);
    primary.set_linked(true);
    const std::string source = bytes_of(run.ply), siblings = run.siblings();
    check(refuses(primary, kPly, run.ply) && bytes_of(run.ply) == source && run.siblings() == siblings,
          "two materials in a sibling: nothing is written");
}

void test_name_taken(const fs::path& dir) {
    const Run run(dir);
    auto doc = open(run.obj);
    cut(doc);
    std::ofstream(dir / "other.png", std::ios::binary) << "mine";
    check(refuses(doc, kObj, dir / "other.obj") && bytes_of(dir / "other.png") == "mine" &&
              !fs::exists(dir / "other.obj") && !fs::exists(dir / "other.mtl"),
          "a copy whose texture name is taken writes nothing");

    write(dir / "m", "gltf", MeshColorMode::None);
    const std::string png = bytes_of(run.png), gltf = bytes_of(dir / "m.gltf");
    check(refuses(doc, kGltf, dir / "m.gltf") && bytes_of(run.png) == png && bytes_of(dir / "m.gltf") == gltf,
          "a copy sharing the source's texture name is refused");

    doc.save(kGlb, (dir / "other.glb").string(), nullptr);
    check(fs::exists(dir / "other.glb"), "a single-file copy beside it is written");
    write(dir / "third", "obj", MeshColorMode::Texture);
    doc.save(kObj, (dir / "third.obj").string(), nullptr);
    check(load(dir / "third.obj").F.size() == 1, "a chosen mesh may be replaced with its own sidecars");
}

void replace_all(const fs::path& path, const std::string& from, const std::string& to) {
    std::string s = bytes_of(path);
    for (size_t at = 0; (at = s.find(from, at)) != std::string::npos; at += to.size())
        s.replace(at, from.size(), to);
    std::ofstream(path, std::ios::binary) << s;
}

// chair.<fmt> whose sidecars go by other names, then a file of the user's.
void foreign(const fs::path& dir, const std::string& fmt, const std::string& mine) {
    fs::create_directories(dir);
    write(dir / "chair", fmt.c_str(), MeshColorMode::Texture);
    fs::rename(dir / "chair.png", dir / "wood.png");
    if (fmt == "obj") {
        fs::rename(dir / "chair.mtl", dir / "materials.mtl");
        replace_all(dir / "chair.obj", "chair.mtl", "materials.mtl");
        replace_all(dir / "materials.mtl", "chair.png", "wood.png");
    } else {
        fs::rename(dir / "chair.bin", dir / "data.bin");
        replace_all(dir / "chair.gltf", "chair.bin", "data.bin");
        replace_all(dir / "chair.gltf", "chair.png", "wood.png");
    }
    std::ofstream(dir / mine, std::ios::binary) << "mine";
}

void test_foreign_sidecars(const fs::path& dir) {
    const struct { const char* fmt; const char* mine; int target; } cases[] = {
        {"obj", "chair.png", kObj}, {"obj", "chair.mtl", kObj},
        {"gltf", "chair.png", kGltf}, {"gltf", "chair.bin", kGltf}};
    for (const auto& c : cases) {
        const fs::path at = dir / (std::string(c.fmt) + c.mine);
        foreign(at, c.fmt, c.mine);
        const fs::path chosen = at / (std::string("chair.") + c.fmt);
        const std::string before = bytes_of(chosen);
        auto doc = open(chosen);
        cut(doc);
        check(refuses(doc, c.target, chosen) && bytes_of(chosen) == before && bytes_of(at / c.mine) == "mine",
              (std::string(c.fmt) + " in place keeps an unrelated " + c.mine).c_str());

        write(at / "other", "ply", MeshColorMode::None);
        auto other = open(at / "other.ply");
        // A PLY source writes no texture: of these files its copy makes only the .bin.
        if (std::string(c.mine) != "chair.bin") continue;
        check(refuses(other, c.target, chosen) && bytes_of(chosen) == before && bytes_of(at / c.mine) == "mine",
              (std::string(c.fmt) + " replaced by a copy keeps an unrelated " + c.mine).c_str());
    }

    // A textured copy picked over a mesh that names another texture.
    foreign(dir / "copy", "obj", "chair.png");
    write(dir / "copy" / "other", "obj", MeshColorMode::Texture);
    auto other = open(dir / "copy" / "other.obj");
    const std::string chosen = bytes_of(dir / "copy" / "chair.obj");
    check(refuses(other, kObj, dir / "copy" / "chair.obj") && bytes_of(dir / "copy" / "chair.obj") == chosen &&
              bytes_of(dir / "copy" / "chair.png") == "mine",
          "a textured copy keeps the png beside the chosen obj");

    const Run run(dir / "sibling");
    fs::rename(run.png, run.obj.parent_path() / "wood.png");
    replace_all(run.mtl, "m.png", "wood.png");
    std::ofstream(run.png, std::ios::binary) << "mine";
    auto doc = open(run.ply);
    doc.set_siblings({run.ply.string(), run.obj.string()});
    cut(doc);
    doc.set_linked(true);
    const std::string source = bytes_of(run.ply), obj = bytes_of(run.obj);
    check(refuses(doc, kPly, run.ply) && bytes_of(run.ply) == source && bytes_of(run.obj) == obj &&
              bytes_of(run.png) == "mine",
          "a sibling beside an unrelated png: nothing is written");
}

// An obj+jpg and a gltf+png of one run: m.png belongs to the gltf alone.
void test_mixed_textures(const fs::path& dir) {
    fs::create_directories(dir);
    write(dir / "m", "obj+jpg", MeshColorMode::Texture);
    write(dir / "m", "gltf", MeshColorMode::Texture, 40);
    const std::string png = bytes_of(dir / "m.png"), gltf = bytes_of(dir / "m.gltf");
    auto doc = open(dir / "m.obj");
    cut(doc);
    doc.save(kObj, (dir / "m.obj").string(), nullptr);
    check(load(dir / "m.obj").F.size() == 1 && bytes_of(dir / "m.png") == png &&
              bytes_of(dir / "m.gltf") == gltf,
          "saving a jpg obj leaves the gltf's png");

    write(dir / "m", "ply", MeshColorMode::None);
    auto primary = open(dir / "m.ply");
    primary.set_siblings({(dir / "m.ply").string(), (dir / "m.obj").string(), (dir / "m.gltf").string()});
    cut(primary);
    primary.set_linked(true);
    primary.save(kPly, (dir / "m.ply").string(), nullptr);
    check(load(dir / "m.obj").F.size() == 1 && load(dir / "m.gltf").F.size() == 1 &&
              bytes_of(dir / "m.mtl").find("m.jpg") != std::string::npos,
          "all files keeps each sibling's texture format");
}

}  // namespace

int main() {
    const fs::path dir = fs::temp_directory_path() / ("ss_mesh_save_test_" +
        std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    try {
        test_copy(dir / "copy");
        test_in_place(dir / "place");
        test_materials(dir / "materials");
        test_name_taken(dir / "name");
        test_foreign_sidecars(dir / "foreign");
        test_mixed_textures(dir / "mixed");
    } catch (const std::exception& e) {
        check(false, e.what());
    }
    std::error_code ec;
    fs::remove_all(dir, ec);
    std::printf("%s\n", g_fail ? "FAILED" : "all passed");
    return g_fail ? 1 : 0;
}
