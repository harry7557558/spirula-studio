// mesh_format_roundtrip -- every format the mesher writes reads back, and a
// run asking for several colors writes each of them exactly once.
//
//   ./build_vulkan/mesh_format_roundtrip
//
// The writers and the reader are two hand-written implementations of the same
// five container formats; nothing but a round trip keeps them honest.

#include "core/SourcePath.h"
#include "data/Json.h"
#include "mesh/MeshExport.h"
#include "mesh/MeshImport.h"
#include "mesh/MeshOutputFiles.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

int g_fail = 0;

void check(bool ok, const char* what, int line) {
    if (ok) return;
    std::printf("FAIL %s:%d  %s\n", SS_FILE, line, what);
    g_fail++;
}
#define CHECK(cond) check((cond), #cond, __LINE__)

const fs::path& scratch() {
    static const fs::path dir = [] {
        auto path = fs::temp_directory_path() /
                    ("ss_mesh_format_test_" + std::to_string(std::random_device{}()));
        if (!fs::create_directory(path))
            throw std::runtime_error("mesh test scratch already exists");
        return path;
    }();
    return dir;
}

// A tetrahedron: four vertices, four faces, every one of them wound outward.
meshing::MeshData tetra(meshing::MeshColorMode mode) {
    meshing::MeshData m;
    m.V = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
    m.F = {{0, 2, 1}, {0, 1, 3}, {0, 3, 2}, {1, 2, 3}};
    meshing::compute_vertex_normals(m);
    if (mode == meshing::MeshColorMode::Vertex)
        m.C = {{255, 0, 0}, {0, 255, 0}, {0, 0, 255}, {255, 255, 0}};
    if (mode == meshing::MeshColorMode::Texture) {
        m.UV = {{0, 0}, {1, 0}, {0, 1}, {1, 1}};
        m.tex_width = m.tex_height = 2;
        m.texture.assign(2 * 2 * 3, 128);
    }
    return m;
}

void test_roundtrip(const char* fmt, meshing::MeshColorMode mode,
                    const std::string& label = "tetra") {
    const meshing::MeshData src = tetra(mode);
    meshing::MeshFormatSpec spec;
    spec.fmt = fmt;
    const std::string base =
        (scratch() / (label + "_" + fmt + "_" +
                      meshing::mesh_color_token(mode))).string();
    meshing::write_mesh(src, mode, spec, base, /*verbose=*/false);

    meshing::MeshData back;
    std::string error;
    const bool ok = meshing::read_mesh(base + "." + fmt, back, error);
    if (!ok) std::printf("  read_mesh(%s): %s\n", fmt, error.c_str());
    CHECK(ok);
    if (!ok) return;
    if (spec.fmt == "gltf" || spec.fmt == "glb") {
        CHECK(back.V == src.V);
        CHECK(back.F == src.F);
    }
    CHECK(back.F.size() == src.F.size());
    // STL and a fan-triangulated OBJ may not share vertices the way the source
    // did; the surface is what has to survive, so compare its extent.
    float lo[3] = {1e30f, 1e30f, 1e30f}, hi[3] = {-1e30f, -1e30f, -1e30f};
    for (const auto& v : back.V)
        for (int c = 0; c < 3; c++) {
            lo[c] = std::min(lo[c], v[c]);
            hi[c] = std::max(hi[c], v[c]);
        }
    for (int c = 0; c < 3; c++) {
        CHECK(std::fabs(lo[c] - 0.0f) < 1e-5f);
        CHECK(std::fabs(hi[c] - 1.0f) < 1e-5f);
    }
    if (mode == meshing::MeshColorMode::Vertex && std::string(fmt) != "obj")
        CHECK(back.C.size() == back.V.size());
    if (mode == meshing::MeshColorMode::Texture)
        CHECK(back.tex_width == 2 && back.tex_height == 2);
}

const JsonValue* first_field(const JsonValue& json, const char* array, const char* key) {
    const JsonValue* entries = json.find(array);
    return entries && !entries->arr.empty() ? entries->arr[0].find(key) : nullptr;
}

void test_gltf_json(const char* fmt) {
    const auto mode = meshing::MeshColorMode::Texture;
    const auto spec = meshing::parse_one_mesh_format(fmt);
    const bool glb = spec.fmt == "glb";
#ifdef _WIN32
    const std::string label = "tetra sample #%25";
    const std::string encoded_label = "tetra%20sample%20%23%2525";
#else
    const std::string label = R"(tetra "sample" \ #?%25)";
    const std::string encoded_label = "tetra%20%22sample%22%20%5C%20%23%3F%2525";
#endif
    const std::string base = (scratch() / label).string();
    meshing::write_mesh(tetra(mode), mode, spec, base, /*verbose=*/false);
    meshing::MeshData back;
    std::string error;
    CHECK(meshing::read_mesh(base + "." + fmt, back, error));
    CHECK(back.tex_width == 2 && back.tex_height == 2);
    std::ifstream file(base + "." + fmt, std::ios::binary);
    const std::string raw{std::istreambuf_iterator<char>(file), {}};
    JsonValue json;
    try {
        if (glb) {
            CHECK(raw.size() >= 20 && raw.compare(16, 4, "JSON") == 0);
            if (raw.size() < 20 || raw.compare(16, 4, "JSON") != 0) return;
            uint32_t size;
            std::memcpy(&size, raw.data() + 12, sizeof size);
            CHECK(size <= raw.size() - 20);
            if (size > raw.size() - 20) return;
            json = json_parse(raw.substr(20, size));
        } else {
            json = json_parse(raw);
        }
    } catch (const std::exception& e) {
        std::printf("  %s export JSON: %s\n", fmt, e.what());
        CHECK(false);
        return;
    }
    const auto* name = first_field(json, "nodes", "name");
    CHECK(name && name->as_string() == label);
    const auto* bin = first_field(json, "buffers", "uri");
    const auto* image = first_field(json, "images", "uri");
    if (glb) {
        CHECK(!bin && !image);
    } else {
        CHECK(bin && bin->as_string() == encoded_label + ".bin");
        CHECK(image && image->as_string() == encoded_label + ".png");
    }
}

// Counts a damaged PLY declares end in an error, not an allocation.
void test_ply_counts() {
    auto reads = [](const std::string& vertices, const std::string& list,
                    const char* extra_element = "") {
        const std::string path = (scratch() / "counts.ply").string();
        std::ofstream(path, std::ios::binary)
            << "ply\nformat ascii 1.0\nelement vertex " << vertices
            << "\nproperty float x\nproperty float y\nproperty float z\nelement face 1\n"
               "property list int int vertex_indices\n" << extra_element << "end_header\n"
               "0 0 0\n1 0 0\n0 1 0\n" << list << " 0 1 2";
        meshing::MeshData m;
        std::string error;
        try { return meshing::read_mesh(path, m, error) ? "ok" : "error"; }
        catch (const std::exception&) { return "threw"; }
    };
    CHECK(reads("3", "3") == std::string("ok"));
    CHECK(reads("1099511627776", "3") == std::string("error"));
    CHECK(reads("9223372036854775807", "3") == std::string("error"));
    CHECK(reads("-1", "3") == std::string("error"));
    CHECK(reads("3", "3", "element edge -1\n") == std::string("error"));
    CHECK(reads("3", "2147483647") == std::string("error"));
}

std::string bytes_of(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

meshing::MeshData moved_tetra(meshing::MeshColorMode mode) {
    meshing::MeshData m = tetra(mode);
    for (auto& v : m.V) v[0] += 3.0f;
    for (auto& t : m.texture) t = 30;
    return m;
}

// A save puts a new file in place; the old one is never written into.
void test_replaces(const char* fmt, meshing::MeshColorMode mode) {
    const auto spec = meshing::parse_one_mesh_format(fmt);
    const std::string base = (scratch() / (std::string("replace_") + fmt)).string();
    meshing::write_mesh(tetra(mode), mode, spec, base, /*verbose=*/false);
    const auto paths = meshing::mesh_output_paths(spec, mode, base);
    std::vector<std::string> old;
    for (const auto& p : paths) {
        fs::create_hard_link(p, p + ".link");
        old.push_back(bytes_of(p));
    }
    meshing::write_mesh(moved_tetra(mode), mode, spec, base, /*verbose=*/false);
    for (size_t i = 0; i < paths.size(); i++) CHECK(bytes_of(paths[i] + ".link") == old[i]);
    CHECK(bytes_of(paths[0]) != old[0]);
}

void test_failed_sidecar() {
    const auto mode = meshing::MeshColorMode::Texture;
    const auto spec = meshing::parse_one_mesh_format("obj");
    const fs::path dir = scratch() / "sidecar";
    const std::string base = (dir / "m").string();
    meshing::write_mesh(tetra(mode), mode, spec, base, /*verbose=*/false);
    const std::string old = bytes_of(base + ".obj");
    fs::remove(base + ".mtl");
    fs::create_directory(base + ".mtl");
    bool threw = false;
    try { meshing::write_mesh(moved_tetra(mode), mode, spec, base, false); }
    catch (const std::exception&) { threw = true; }
    CHECK(threw);
    CHECK(bytes_of(base + ".obj") == old);
    CHECK(std::distance(fs::directory_iterator(dir), fs::directory_iterator{}) == 3);
}

void test_failed_main_publish() {
    const auto mode = meshing::MeshColorMode::None;
    const fs::path dir = scratch() / "publish";
    const fs::path base = dir / "mesh";
    const fs::path main = dir / "mesh.gltf", bin = dir / "mesh.bin";
    const fs::path old_main = dir / "mesh.original", new_sidecar = dir / "mesh.png";
    meshing::write_mesh(tetra(mode), mode, meshing::parse_one_mesh_format("gltf"), base.string(), false);
    const std::string old_bin = bytes_of(bin);
    {
        meshing::MeshOutputFiles files;
        files.add(main) << "new mesh";
        files.add(bin) << "shorter buffer";
        files.add(new_sidecar) << "new texture";
        // Block the final rename after staging, on every supported filesystem.
        fs::rename(main, old_main);
        fs::create_directory(main);
        bool threw = false;
        try { files.publish(); }
        catch (const std::exception&) { threw = true; }
        CHECK(threw);
        CHECK(bytes_of(bin) == old_bin);
        CHECK(!fs::exists(new_sidecar));
        CHECK(fs::is_directory(main));
    }
    fs::remove(main);
    fs::rename(old_main, main);
    meshing::MeshData saved;
    std::string error;
    CHECK(meshing::read_mesh(main.string(), saved, error));
    CHECK(saved.F == tetra(mode).F);
    CHECK(std::distance(fs::directory_iterator(dir), fs::directory_iterator{}) == 2);
}

void test_materials() {
    auto load = [](const fs::path& path) {
        meshing::MeshData m;
        std::string error;
        CHECK(meshing::read_mesh(path.string(), m, error));
        return m.multi_material;
    };
    const fs::path obj = scratch() / "materials.obj";
    const std::string head = "v 0 0 0\nv 1 0 0\nv 0 1 0\nv 0 0 1\n";
    std::ofstream(obj) << head << "usemtl a\nf 1 2 3\nusemtl b\nf 1 2 4\n";
    CHECK(load(obj));
    std::ofstream(obj) << head << "usemtl a\nf 1 2 3\nusemtl a\nf 1 2 4\n";
    CHECK(!load(obj));

    const float pos[9] = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    std::ofstream(scratch() / "materials.bin", std::ios::binary)
        .write(reinterpret_cast<const char*>(pos), sizeof pos);
    auto gltf = [](int second) {
        return "{\"asset\":{\"version\":\"2.0\"},\"buffers\":[{\"uri\":\"materials.bin\","
               "\"byteLength\":36}],\"bufferViews\":[{\"buffer\":0,\"byteLength\":36}],"
               "\"accessors\":[{\"bufferView\":0,\"componentType\":5126,\"count\":3,"
               "\"type\":\"VEC3\"}],\"materials\":[{},{}],\"meshes\":[{\"primitives\":["
               "{\"attributes\":{\"POSITION\":0},\"material\":0},"
               "{\"attributes\":{\"POSITION\":0},\"material\":" + std::to_string(second) + "}]}]}";
    };
    const fs::path file = scratch() / "materials.gltf";
    std::ofstream(file) << gltf(1);
    CHECK(load(file));
    std::ofstream(file) << gltf(0);
    CHECK(!load(file));
}

// The plan is what decides where each file lands, so it is what has to be
// right before a three-minute run writes anything.
void test_plan() {
    const std::vector<meshing::MeshFormatSpec> ply_glb = {
        meshing::parse_one_mesh_format("ply"),
        meshing::parse_one_mesh_format("glb")};

    // One colour: the names a run has always had, no suffix.
    auto one = meshing::plan_mesh_outputs(
        ply_glb, {meshing::MeshColorMode::Vertex}, "out/mesh");
    CHECK(one.size() == 2);
    for (const auto& r : one) CHECK(r.base == "out/mesh");

    // Two: each writes at its own base, and the pair PLY cannot carry is
    // dropped rather than failing the run.
    std::vector<std::string> dropped;
    auto two = meshing::plan_mesh_outputs(
        ply_glb, {meshing::MeshColorMode::Vertex, meshing::MeshColorMode::Texture},
        "out/mesh", &dropped);
    CHECK(two.size() == 3);
    CHECK(dropped.size() == 1);
    for (const auto& r : two) {
        CHECK(r.base != "out/mesh");
        CHECK(!(r.spec.fmt == "ply" && r.mode == meshing::MeshColorMode::Texture));
    }

    // Nothing at all is the mistake, and it comes back empty.
    auto none = meshing::plan_mesh_outputs(
        {meshing::parse_one_mesh_format("stl")},
        {meshing::MeshColorMode::Texture}, "out/mesh");
    CHECK(none.empty());

    // A colour list parses like a format list, and rejects what it should.
    const auto modes = meshing::parse_mesh_colors("texture, none");
    CHECK(modes.size() == 2);
    CHECK(modes[0] == meshing::MeshColorMode::Texture);
    bool threw = false;
    try { meshing::parse_mesh_colors("vertex,vertex"); }
    catch (const std::exception&) { threw = true; }
    CHECK(threw);

    // An --output that already carries an extension means the same thing.
    CHECK(meshing::mesh_output_strip_ext("out/mesh.glb") == "out/mesh");
    CHECK(meshing::mesh_output_strip_ext("out/mesh") == "out/mesh");
}

}  // namespace


int main() {
    for (const char* fmt : {"ply", "gltf", "glb"})
        test_roundtrip(fmt, meshing::MeshColorMode::Vertex);
    for (const char* fmt : {"ply", "obj", "gltf", "glb", "stl"})
        test_roundtrip(fmt, meshing::MeshColorMode::None);
    for (const char* fmt : {"obj", "gltf", "glb"})
        test_roundtrip(fmt, meshing::MeshColorMode::Texture);
    for (const char* fmt : {"gltf", "glb"})
        test_gltf_json(fmt);
    test_ply_counts();
    test_plan();
    for (const char* fmt : {"ply", "stl"})
        test_replaces(fmt, meshing::MeshColorMode::None);
    for (const char* fmt : {"obj", "gltf", "glb"})
        test_replaces(fmt, meshing::MeshColorMode::Texture);
    test_failed_sidecar();
    test_failed_main_publish();
    test_materials();
    fs::remove_all(scratch());

    if (g_fail) {
        std::printf("mesh_format_roundtrip: %d failure(s)\n", g_fail);
        return 1;
    }
    std::printf("mesh_format_roundtrip: OK\n");
    return 0;
}
