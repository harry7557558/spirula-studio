// Scene files whose counts, offsets, indices or nesting do not fit their own
// bytes are refused with an error. A second argument runs one case by name.

#include "checkpoint/SplatFormats.h"
#include "data/E57Reader.h"
#include "data/Json.h"
#include "data/LabelField.h"
#include "data/PointCloudFile.h"
#include "data/Region.h"
#include "data/Yaml.h"
#include "data/tests/E57TestFile.h"
#include "mesh/MeshImport.h"

#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>

namespace fs = std::filesystem;
using namespace spirula;

namespace {

int failures = 0;
std::string only;
fs::path dir;

std::string save(const std::string& name, const std::string& bytes) {
    const std::string path = (dir / name).string();
    std::ofstream(path, std::ios::binary).write(bytes.data(), (std::streamsize)bytes.size());
    return path;
}

// `load` returns an empty string on success and the reader's message otherwise;
// a std::runtime_error is the same refusal, any other exception is a failure.
void run(const char* name, bool want_ok, const std::function<std::string()>& load) {
    if (!only.empty() && only != name) return;
    std::printf("%s: ", name);
    std::fflush(stdout);
    std::string error;
    try {
        error = load();
    } catch (const std::runtime_error& e) {
        error = e.what();
    } catch (const std::exception& e) {
        std::printf("FAIL, %s\n", e.what());
        failures++;
        return;
    }
    const bool pass = error.empty() == want_ok;
    failures += !pass;
    std::printf("%s%s%s\n", pass ? "ok" : "FAIL", error.empty() ? ", loaded" : ", ",
                error.c_str());
    std::fflush(stdout);
}

template <typename T>
void put(std::string& s, T v) { s.append(reinterpret_cast<const char*>(&v), sizeof v); }

std::string mesh(const std::string& name, const std::string& bytes) {
    meshing::MeshData m;
    std::string error;
    if (meshing::read_mesh(save(name, bytes), m, error)) return {};
    return error.empty() ? "failed" : error;
}

std::string ply(const std::string& format, const std::string& elements, const std::string& body) {
    return "ply\nformat " + format + " 1.0\n" + elements + "end_header\n" + body;
}

const std::string kXyz = "property float x\nproperty float y\nproperty float z\n";
const std::string kFaces = "element face 1\nproperty list uchar int vertex_indices\n";
const std::string kTri = "0 0 0\n1 0 0\n0 1 0\n3 0 1 2\n";

std::string tri_bin() {
    std::string b;
    for (float v : {0.f, 0.f, 0.f, 1.f, 0.f, 0.f, 0.f, 1.f, 0.f}) put(b, v);
    return b;
}

// One triangle: `accessor` and `view` are the insides of the position pair.
std::string gltf(const std::string& accessor, const std::string& view,
                 const std::string& image_view = "", int buffer_length = 36) {
    save("tri.bin", tri_bin());
    std::string j = "{\"asset\":{\"version\":\"2.0\"},\"buffers\":[{\"uri\":\"tri.bin\",\"byteLength\":" +
                    std::to_string(buffer_length) + "}],\"bufferViews\":[{" + view + "}" +
                    (image_view.empty() ? "" : ",{" + image_view + "}") + "],"
                    "\"accessors\":[{" + accessor + "}],";
    if (!image_view.empty()) j += "\"images\":[{\"bufferView\":1}],\"textures\":[{\"source\":0}],"
                                  "\"materials\":[{\"pbrMetallicRoughness\":{\"baseColorTexture\":{\"index\":0}}}],";
    j += "\"meshes\":[{\"primitives\":[{\"attributes\":{\"POSITION\":0},\"material\":0}]}]}";
    return mesh("t.gltf", j);
}

const std::string kAcc = "\"bufferView\":0,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"";
const std::string kView = "\"buffer\":0,\"byteLength\":36";

// A Gaussian GLB of n splats with a uint32 index per splat.
std::string splat_glb(uint32_t n, uint32_t first_index, const std::string& pos_view_offset,
                      const std::string& pos_accessor_offset) {
    const int comps[5] = {3, 4, 3, 1, 3};
    std::string bin, views, accessors;
    for (int a = 0; a < 6; ++a) {
        const size_t at = bin.size();
        const int c = a < 5 ? comps[a] : 1;
        for (uint32_t i = 0; i < n; ++i)
            if (a == 5) put(bin, i == 0 ? first_index : i);
            else for (int k = 0; k < c; ++k) put(bin, a == 1 ? (k == 3 ? 1.f : 0.f) : 0.5f);
        const std::string off = a == 0 && !pos_view_offset.empty() ? pos_view_offset : std::to_string(at);
        const size_t len = bin.size() - (a == 0 && !pos_view_offset.empty() ? 0 : at);
        views += std::string(a ? "," : "") + "{\"buffer\":0,\"byteOffset\":" + off +
                 ",\"byteLength\":" + std::to_string(len) + "}";
        accessors += std::string(a ? "," : "") + "{\"bufferView\":" + std::to_string(a) +
                     ",\"componentType\":" + (a == 5 ? "5125" : "5126") +
                     ",\"count\":" + std::to_string(n) + ",\"type\":\"" +
                     (c == 1 ? "SCALAR" : c == 3 ? "VEC3" : "VEC4") + "\"" +
                     (a == 0 && !pos_accessor_offset.empty() ? ",\"byteOffset\":" + pos_accessor_offset : "") + "}";
    }
    std::string json =
        "{\"asset\":{\"version\":\"2.0\"},\"bufferViews\":[" + views + "],\"accessors\":[" + accessors +
        "],\"meshes\":[{\"primitives\":[{\"mode\":0,\"indices\":5,\"attributes\":{\"POSITION\":0,"
        "\"KHR_gaussian_splatting:ROTATION\":1,\"KHR_gaussian_splatting:SCALE\":2,"
        "\"KHR_gaussian_splatting:OPACITY\":3,\"KHR_gaussian_splatting:SH_DEGREE_0_COEF_0\":4},"
        "\"extensions\":{\"KHR_gaussian_splatting\":{\"kernel\":\"ellipse\","
        "\"colorSpace\":\"srgb_rec709_display\"}}}]}]}";
    json.resize((json.size() + 3) & ~size_t(3), ' ');
    std::string out = "glTF";
    put(out, uint32_t(2));
    put(out, uint32_t(12 + 8 + json.size() + 8 + bin.size()));
    put(out, uint32_t(json.size()));
    put(out, uint32_t(0x4e4f534a));
    out += json;
    put(out, uint32_t(bin.size()));
    put(out, uint32_t(0x004e4942));
    return out + bin;
}

std::string splat(const std::string& name, const std::string& bytes) {
    read_splat(save(name, bytes));
    return {};
}

std::string splat_ply(const std::string& format, const std::string& count, const std::string& body) {
    std::string props;
    for (const char* p : {"x", "y", "z", "f_dc_0", "f_dc_1", "f_dc_2", "opacity", "scale_0",
                          "scale_1", "scale_2", "rot_0", "rot_1", "rot_2", "rot_3"})
        props += std::string("property float ") + p + "\n";
    return ply(format, "element vertex " + count + "\n" + props, body);
}

std::string region(const std::string& json) {
    std::string error;
    if (region_from_json(json_parse(json), "", error)) return {};
    return error.empty() ? "failed" : error;
}

std::string region_mesh(const std::string& tri) {
    return region("{\"type\":\"mesh\",\"vertices\":[0,0,0,1,0,0,0,1,0],\"triangles\":[" + tri + "]}");
}

// A field of four seeds and seven nodes, one word of one node overwritten.
std::string label(int node, int word, uint32_t value) {
    const float xyz[12] = {0, 0, 0, 1, 0, 0, 2, 0, 0, 3, 0, 0};
    const int32_t labels[4] = {0, 1, 2, 3};
    const LabelField f = LabelField::build(xyz, labels, nullptr, 4, 1);
    std::string bytes;
    f.write(bytes);
    if (node >= 0)
        std::memcpy(&bytes[24 + f.seeds.size() * 4 + (size_t)node * 32 + (size_t)word * 4], &value, 4);
    LabelField back;
    size_t used = 0;
    return LabelField::read(bytes.data(), bytes.size(), used, back) ? std::string()
                                                                    : "not a field";
}

std::string cloud_ply(const std::string& bytes) {
    cloud::Reader reader(save("cloud.ply", bytes));
    reader.read([](const e57::Point*, size_t) {});
    return {};
}

std::string yaml(const std::string& text) {
    yaml_parse(text);
    return {};
}

std::string repeat(const std::string& s, int n) {
    std::string out;
    for (int i = 0; i < n; ++i) out += s;
    return out;
}

std::string e57_header(uint64_t xml_length) {
    std::string h = "ASTM-E57";
    put(h, uint32_t(1));
    put(h, uint32_t(0));
    for (uint64_t v : {uint64_t(1024), uint64_t(48), xml_length, uint64_t(1024)}) put(h, v);
    h.resize(1024, '\0');
    return h;
}

std::string e57_blob(uint64_t length) {
    e57test::Spec spec;
    spec.points = {{1, 2, 3, 1, 2, 3, 0}};
    spec.blob = "jpeg";
    spec.images = {"<pinholeRepresentation type=\"Structure\">{BLOB}</pinholeRepresentation>"};
    e57::Reader reader(save("blob.e57", e57test::build(spec)));
    e57::Blob blob = reader.images().at(0).jpeg;
    if (length) blob.length = length;
    return reader.read_blob(blob).size() == 4 ? std::string() : "wrong size";
}

// Loaded, or refused for another reason than `why`, comes back as loaded.
std::string refused_as(const std::string& why, const std::function<std::string()>& load) {
    std::string error;
    try {
        error = load();
    } catch (const std::exception& e) {
        error = e.what();
    }
    if (error.find(why) != std::string::npos) return error;
    std::printf("(got: %s) ", error.c_str());
    return {};
}

std::string e57_scan(int64_t count, bool zero_width, int packet_length) {
    e57test::Spec spec;
    spec.points = {{1, 2, 3, 1, 2, 3, 0}};
    std::string bytes = e57test::build(spec);
    if (packet_length) bytes[82] = char(packet_length - 1), bytes[83] = 0;
    e57::Reader reader(save("scan.e57", bytes));
    e57::Scan scan = reader.scans().at(0);
    scan.count = count;
    if (zero_width) {
        for (e57::Field& f : scan.fields) {
            f.kind = e57::Field::Kind::Integer;
            f.bits = 0;
            f.minimum = 0;
        }
        scan.fields.front().minimum = 1;
    }
    size_t decoded = 0;
    reader.read_points(scan, [&](const e57::Point*, size_t n) { decoded += n; });
    return decoded == uint64_t(count) ? std::string() : "wrong decoded point count";
}

}  // namespace

int main(int argc, char** argv) {
    if (argc > 2) only = argv[2];
    dir = fs::temp_directory_path() /
          ("ss_bounds_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(dir);

    const std::string le = "binary_little_endian";
    const std::string vx = "element vertex 3\n" + kXyz;
    std::string face;
    put(face, uint8_t(3));
    for (int32_t i : {0, 1, 2}) put(face, i);

    run("mesh_ply_ascii", true, [&] { return mesh("a.ply", ply("ascii", vx + kFaces, kTri)); });
    run("mesh_ply_binary", true, [&] { return mesh("a.ply", ply(le, vx + kFaces, tri_bin() + face)); });
    run("mesh_ply_junk_count", false, [&] {
        return mesh("a.ply", ply(le, "element junk 2000000000000\nproperty float a\n" + vx + kFaces,
                                 tri_bin() + face));
    });
    run("mesh_ply_negative_count", false, [&] {
        return mesh("a.ply", ply("ascii", "element vertex -1\n" + kXyz + kFaces, kTri));
    });
    run("mesh_ply_truncated_ascii", false, [&] {
        return mesh("a.ply", ply("ascii", vx + "element face 2\nproperty list uchar int vertex_indices\n", kTri));
    });
    run("mesh_ply_truncated_binary", false, [&] {
        return mesh("a.ply", ply(le, vx + kFaces, tri_bin() + face.substr(0, 5)));
    });

    run("gltf_valid", true, [&] { return gltf(kAcc, kView); });
    run("gltf_accessor_outside_view", false, [&] {
        return refused_as("accessor runs past", [&] { return gltf(kAcc, "\"buffer\":0,\"byteLength\":24"); });
    });
    run("gltf_view_outside_backing_buffer", false, [&] {
        return refused_as("bufferView runs past", [&] {
            return gltf(kAcc, "\"buffer\":0,\"byteLength\":40", "", 40);
        });
    });
    run("gltf_view_outside_declared_buffer", false, [&] {
        return refused_as("bufferView runs past", [&] { return gltf(kAcc, kView, "", 24); });
    });
    run("gltf_no_component_type", false, [&] {
        return gltf("\"bufferView\":0,\"count\":3,\"type\":\"VEC3\"", kView);
    });
    run("gltf_negative_offset", false, [&] { return gltf(kAcc + ",\"byteOffset\":-1000000000", kView); });
    run("gltf_negative_view_offset", false, [&] { return gltf(kAcc, kView + ",\"byteOffset\":-1000000000"); });
    run("gltf_negative_stride", false, [&] { return gltf(kAcc, kView + ",\"byteStride\":-12"); });
    run("gltf_negative_count", false, [&] {
        return gltf("\"bufferView\":0,\"componentType\":5126,\"count\":-3,\"type\":\"VEC3\"", kView);
    });
    run("gltf_negative_view", false, [&] {
        return gltf("\"bufferView\":-5,\"componentType\":5126,\"count\":3,\"type\":\"VEC3\"", kView);
    });
    run("gltf_huge_zero_accessor", false, [&] {
        return gltf("\"componentType\":5126,\"count\":100000,\"type\":\"VEC3\"", kView);
    });
    run("gltf_image_negative", false, [&] {
        return gltf(kAcc, kView, "\"buffer\":0,\"byteOffset\":-1000000,\"byteLength\":16");
    });

    run("glb_splat_valid", true, [&] { return splat("a.glb", splat_glb(4096, 0, "", "")); });
    run("glb_splat_offset_wrap", false, [&] {
        return splat("a.glb", splat_glb(4096, 0, "4096", "18446744073709547520"));
    });
    run("glb_splat_index", false, [&] { return splat("a.glb", splat_glb(4096, 4096, "", "")); });

    run("splat_ply_valid", true, [&] { return splat("s.ply", splat_ply(le, "1", std::string(56, '\0'))); });
    run("splat_ply_valid_ascii", true, [&] {
        return splat("s.ply", splat_ply("ascii", "1", "0 0 0 0 0 0 0 0 0 0 1 0 0 0"));
    });
    run("splat_ply_huge_count", false, [&] {
        return splat("s.ply", splat_ply(le, "1000000000000", std::string(56, '\0')));
    });
    run("splat_ply_huge_count_ascii", false, [&] {
        return splat("s.ply", splat_ply("ascii", "1000000000000", "0 0 0 0 0 0 0 0 0 0 1 0 0 0\n"));
    });

    run("region_mesh_valid", true, [&] { return region_mesh("0,1,2"); });
    run("region_mesh_index", false, [&] { return region_mesh("0,1,99"); });
    run("region_mesh_negative", false, [&] { return region_mesh("0,1,-1"); });

    run("label_valid", true, [&] { return label(-1, 0, 0); });
    run("label_self_loop", false, [&] { return label(0, 3, 0); });
    run("label_child_twice", false, [&] { return label(2, 3, 3); });
    run("label_child_past_end", false, [&] { return label(0, 3, 6); });
    run("label_leaf_range", false, [&] { return label(3, 7, 0xFFFFFFFFu); });

    const std::string cv = "element vertex 1\n" + kXyz;
    run("cloud_ply_valid", true, [&] {
        return cloud_ply(ply(le, "element junk 1\nproperty list uchar int v\n" + cv,
                             std::string(1, '\0') + std::string(12, '\0')));
    });
    run("cloud_ply_huge_element", false, [&] {
        return cloud_ply(ply(le, "element junk 1000000000000\nproperty list uchar int v\n" + cv,
                             std::string(13, '\0')));
    });
    run("cloud_ply_negative_element", false, [&] {
        return cloud_ply(ply(le, "element junk -1\nproperty float a\n" + cv, std::string(16, '\0')));
    });
    run("cloud_ply_negative_list", false, [&] {
        std::string body;
        put(body, int8_t(-1));
        return cloud_ply(ply(le, "element junk 1\nproperty list char int v\n" + cv,
                             body + std::string(12, '\0')));
    });

    run("yaml_valid", true, [&] {
        return yaml("a: " + repeat("[", 200) + repeat("]", 200) + "\nb:\n  - c: 1\n    d: {e: [2]}\n");
    });
    run("yaml_deep_flow", false, [&] { return yaml("a: " + repeat("[", 100000) + repeat("]", 100000)); });
    run("yaml_deep_block", false, [&] { return yaml(repeat("- ", 100000) + "a: 1\n"); });

    run("e57_blob_valid", true, [&] { return e57_blob(0); });
    run("e57_blob_length", false, [&] { return e57_blob(~uint64_t(0) - 7); });
    run("e57_xml_length", false, [&] {
        e57::Reader reader(save("x.e57", e57_header(uint64_t(1) << 40)));
        return std::string();
    });

    run("mesh_ply_header_no_newline", false, [&] {
        return refused_as("newline", [&] {
            std::string h = ply("ascii", "element vertex 1\n" + kXyz, "");
            h.pop_back();
            return mesh("a.ply", h);
        });
    });
    run("cloud_ply_header_no_newline", false, [&] {
        return refused_as("end_header", [&] {
            std::string h = ply(le, "element junk 1000000000000\nproperty list uchar int v\n" + cv, "");
            h.pop_back();
            return cloud_ply(h);
        });
    });

    run("e57_scan_valid", true, [&] { return e57_scan(1, false, 0); });
    run("e57_zero_width_valid", true, [&] { return e57_scan(100'000, true, 0); });
    run("e57_short_packet", false, [&] {
        return refused_as("too short", [&] { return e57_scan(1, false, 8); });
    });
    run("e57_zero_width_count", false, [&] {
        return refused_as("decoded point limit of 1000000", [&] { return e57_scan(1'000'001, true, 0); });
    });

    std::error_code ec;
    fs::remove_all(dir, ec);
    std::printf("%d failure(s)\n", failures);
    return failures ? 1 : 0;
}
