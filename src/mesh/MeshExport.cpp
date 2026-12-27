/*
 * MeshExport.cpp -- see MeshExport.h.
 *
 * All writers emit files by hand (PLY/OBJ/GLTF JSON/GLB container); the only
 * shared code is the vendored stb_image_write PNG encoder.
 */

#include "data/JsonWrite.h"
#include "mesh/MeshExport.h"
#include "mesh/MeshLog.h"
#include "mesh/MeshOutputFiles.h"

#include <filesystem>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <iterator>
#include <mutex>
#include <stdexcept>

#ifdef _WIN32
#include <direct.h>
#else
#include <sys/stat.h>
#include <sys/types.h>
#endif

#include "external/stb_image_write.h"

namespace meshing {

namespace mmsg = spirula::i18n::msg::mesh;
namespace fs = std::filesystem;

MeshOutputFiles::Output::Output(const fs::path& path)
    : destination(fs::absolute(spirula::resolve_output_symlink(path))), staged(destination) {}

MeshOutputFiles::Output::~Output() {
    std::error_code ec;
    if (!backup_dir.empty() && !keep_backup) fs::remove_all(backup_dir, ec);
}

void MeshOutputFiles::Output::back_up() {
    if (!fs::exists(destination)) return;
    if (!fs::is_regular_file(destination))
        throw std::runtime_error("mesh sidecar is not a regular file: " + destination.u8string());
    backup_dir = spirula::reserve_file_directory(destination);
    const fs::path backup = backup_dir / destination.filename();
    std::error_code ec;
    fs::create_hard_link(destination, backup, ec);
    if (ec) fs::copy_file(destination, backup);
}

void MeshOutputFiles::Output::restore() {
    if (backup_dir.empty()) fs::remove(destination);
    else spirula::replace_file(backup_dir / destination.filename(), destination);
}

std::ostream& MeshOutputFiles::add(const fs::path& path) {
    return files_.emplace_back(path).staged.stream();
}

void MeshOutputFiles::publish() {
    for (auto& file : files_) file.staged.close_checked();
    if (files_.empty()) return;

    static std::mutex publish_mutex;
    const std::lock_guard<std::mutex> lock(publish_mutex);
    for (auto file = std::next(files_.begin()); file != files_.end(); ++file)
        file->back_up();

    // Keep the old sidecars available until the main file points to the new ones.
    auto file = files_.rbegin();
    try {
        for (; file != files_.rend(); ++file) file->staged.commit();
    } catch (const std::exception& error) {
        std::string recovery_errors;
        for (auto published = file.base(); published != files_.end(); ++published) {
            published->keep_backup = true;
            try {
                published->restore();
                published->keep_backup = false;
            } catch (const std::exception& restore_error) {
                recovery_errors += "\nCannot restore " + published->destination.u8string() +
                                   ": " + restore_error.what();
                if (!published->backup_dir.empty())
                    recovery_errors += "\nPrevious file: " +
                                       (published->backup_dir / published->destination.filename()).u8string();
            }
        }
        if (recovery_errors.empty()) throw;
        throw std::runtime_error(error.what() + recovery_errors);
    }
}

namespace {

// ---------------------------------------------------------------------------
// Small shared helpers
// ---------------------------------------------------------------------------

[[noreturn]] void fail(const std::string& msg) { throw std::runtime_error("mesh export: " + msg); }

std::string basename_of(const std::string& path) {
    size_t p = path.find_last_of("/\\");
    return p == std::string::npos ? path : path.substr(p + 1);
}

// Create every missing directory prefix of `path` (a file path). Failures are
// ignored here; the subsequent fopen reports real problems with context.
void ensure_parent_dirs(const std::string& path) {
    for (size_t i = 1; i < path.size(); ++i) {
#ifdef _WIN32
        if (path[i] != '/' && path[i] != '\\') continue;
#else
        if (path[i] != '/') continue;
#endif
        std::string dir = path.substr(0, i);
#ifdef _WIN32
        _mkdir(dir.c_str());
#else
        mkdir(dir.c_str(), 0755);
#endif
    }
}

// sRGB (display, [0,1]) -> linear. glTF COLOR_0 is a linear multiplier, so
// the baked display-referred colors are linearized on export.
inline float srgb_to_linear(float c) {
    return c <= 0.04045f ? c / 12.92f : std::pow((c + 0.055f) / 1.055f, 2.4f);
}

std::vector<unsigned char> encode_tex_mem(const MeshData& mesh,
                                          const MeshFormatSpec& spec) {
    std::vector<unsigned char> out;
    out.reserve((size_t)mesh.tex_width * mesh.tex_height);  // rough
    auto sink = [](void* ctx, void* data, int size) {
        auto* v = static_cast<std::vector<unsigned char>*>(ctx);
        v->insert(v->end(), (unsigned char*)data, (unsigned char*)data + size);
    };
    int ok = spec.jpeg
        ? stbi_write_jpg_to_func(sink, &out, mesh.tex_width, mesh.tex_height, 3,
                                 mesh.texture.data(), spec.quality)
        : stbi_write_png_to_func(sink, &out, mesh.tex_width, mesh.tex_height, 3,
                                 mesh.texture.data(), mesh.tex_width * 3);
    if (!ok) fail(std::string("failed to encode texture ") + spec.tex_ext());
    return out;
}

void write_tex_file(const MeshData& mesh, const MeshFormatSpec& spec,
                    MeshOutputFiles& files, const std::string& path) {
    const std::vector<unsigned char> img = encode_tex_mem(mesh, spec);
    files.add(path).write((const char*)img.data(), img.size());
}

void check_mesh(const MeshData& mesh, MeshColorMode mode) {
    if (mode == MeshColorMode::Vertex && mesh.C.size() != mesh.V.size())
        fail("vertex-color mode but mesh has no per-vertex colors");
    if (mode == MeshColorMode::Texture) {
        if (mesh.UV.size() != mesh.V.size())
            fail("texture mode but mesh has no per-vertex UVs");
        if (mesh.tex_width <= 0 || mesh.tex_height <= 0 ||
            mesh.texture.size() != (size_t)mesh.tex_width * mesh.tex_height * 3)
            fail("texture mode but the baked texture is missing/mis-sized");
    }
}

// ---------------------------------------------------------------------------
// PLY (binary little-endian)
// ---------------------------------------------------------------------------

void write_ply_file(const MeshData& mesh, MeshColorMode mode,
                    MeshOutputFiles& files, const std::string& base) {
    const bool has_n = mesh.N.size() == mesh.V.size();
    const bool has_c = mode == MeshColorMode::Vertex;
    std::ostream& f = files.add(base + ".ply");
    f << "ply\nformat binary_little_endian 1.0\n";
    f << "comment generated by Spirula Studio meshing\n";
    f << "element vertex " << mesh.V.size() << "\n";
    f << "property float x\nproperty float y\nproperty float z\n";
    if (has_n)
        f << "property float nx\nproperty float ny\nproperty float nz\n";
    if (has_c)
        f << "property uchar red\nproperty uchar green\nproperty uchar blue\n";
    f << "element face " << mesh.F.size() << "\n";
    f << "property list uchar int vertex_indices\n";
    f << "end_header\n";

    // row-buffered writes (a row is at most 6 floats + 3 bytes)
    std::vector<char> buf;
    buf.reserve(1 << 20);
    auto put = [&](const void* p, size_t n) {
        const char* c = (const char*)p;
        buf.insert(buf.end(), c, c + n);
        if (buf.size() > (1 << 20) - 64) { f.write(buf.data(), buf.size()); buf.clear(); }
    };
    for (size_t i = 0; i < mesh.V.size(); ++i) {
        put(mesh.V[i].data(), 12);
        if (has_n) put(mesh.N[i].data(), 12);
        if (has_c) put(mesh.C[i].data(), 3);
    }
    for (const auto& t : mesh.F) {
        unsigned char n3 = 3;
        put(&n3, 1);
        int idx[3] = {t[0], t[1], t[2]};
        put(idx, sizeof idx);
    }
    f.write(buf.data(), buf.size());
}

// ---------------------------------------------------------------------------
// STL (binary)
//
// Geometry only, and every triangle carries its own three vertices: that is
// the whole format. The facet normal is the one the file stores.
// ---------------------------------------------------------------------------

void write_stl_file(const MeshData& mesh, MeshOutputFiles& files,
                    const std::string& base) {
    std::ostream& f = files.add(base + ".stl");
    char header[80] = {};
    std::snprintf(header, sizeof header, "Spirula Studio meshing");
    f.write(header, 80);
    const uint32_t n = (uint32_t)mesh.F.size();
    f.write((const char*)&n, 4);

    std::vector<char> buf;
    buf.reserve(1 << 20);
    auto put = [&](const void* p, size_t n2) {
        const char* c = (const char*)p;
        buf.insert(buf.end(), c, c + n2);
        if (buf.size() > (1 << 20) - 64) { f.write(buf.data(), buf.size()); buf.clear(); }
    };
    for (const auto& t : mesh.F) {
        const auto &A = mesh.V[t[0]], &B = mesh.V[t[1]], &C = mesh.V[t[2]];
        float e1[3] = {B[0] - A[0], B[1] - A[1], B[2] - A[2]};
        float e2[3] = {C[0] - A[0], C[1] - A[1], C[2] - A[2]};
        float nx[3] = {e1[1] * e2[2] - e1[2] * e2[1],
                       e1[2] * e2[0] - e1[0] * e2[2],
                       e1[0] * e2[1] - e1[1] * e2[0]};
        const float len = std::sqrt(nx[0]*nx[0] + nx[1]*nx[1] + nx[2]*nx[2]);
        if (len > 0.0f) for (float& v : nx) v /= len;
        put(nx, 12);
        put(A.data(), 12);
        put(B.data(), 12);
        put(C.data(), 12);
        const uint16_t attr = 0;
        put(&attr, 2);
    }
    f.write(buf.data(), buf.size());
}

// ---------------------------------------------------------------------------
// OBJ (+ MTL + PNG when textured)
// ---------------------------------------------------------------------------

void write_obj_file(const MeshData& mesh, MeshColorMode mode,
                    const MeshFormatSpec& spec, MeshOutputFiles& files,
                    const std::string& base) {
    const bool has_uv = mode == MeshColorMode::Texture;
    const bool has_n = mesh.N.size() == mesh.V.size();
    const std::string name = basename_of(base);

    std::ostream& f = files.add(base + ".obj");
    char line[256];
    auto put = [&](const char* fmt, auto... v) {
        f.write(line, std::snprintf(line, sizeof line, fmt, v...));
    };

    f << "# generated by Spirula Studio meshing\n";
    if (has_uv) f << "mtllib " << name << ".mtl\n";
    f << "o " << name << "\n";
    for (const auto& v : mesh.V)
        put("v %.7g %.7g %.7g\n", v[0], v[1], v[2]);
    if (has_uv)
        for (const auto& uv : mesh.UV)     // OBJ v runs bottom-up
            put("vt %.7g %.7g\n", uv[0], 1.0f - uv[1]);
    if (has_n)
        for (const auto& n : mesh.N)
            put("vn %.5g %.5g %.5g\n", n[0], n[1], n[2]);
    if (has_uv) f << "usemtl " << name << "\n";
    for (const auto& t : mesh.F) {
        int a = t[0] + 1, b = t[1] + 1, c = t[2] + 1;
        if (has_uv && has_n)
            put("f %d/%d/%d %d/%d/%d %d/%d/%d\n", a,a,a, b,b,b, c,c,c);
        else if (has_uv)
            put("f %d/%d %d/%d %d/%d\n", a,a, b,b, c,c);
        else if (has_n)
            put("f %d//%d %d//%d %d//%d\n", a,a, b,b, c,c);
        else
            put("f %d %d %d\n", a, b, c);
    }

    if (has_uv) {
        files.add(base + ".mtl")
            << "newmtl " << name << "\nKa 1 1 1\nKd 1 1 1\nKs 0 0 0\nd 1\nillum 1\nmap_Kd "
            << name << "." << spec.tex_ext() << "\n";
        write_tex_file(mesh, spec, files, base + "." + spec.tex_ext());
    }
}

// ---------------------------------------------------------------------------
// glTF 2.0 (.gltf JSON + .bin [+ .png], or single-file .glb)
// ---------------------------------------------------------------------------

inline void pad_to_4(std::vector<unsigned char>& v, unsigned char fill) {
    while (v.size() % 4) v.push_back(fill);
}

void append_bytes(std::vector<unsigned char>& v, const void* p, size_t n) {
    const unsigned char* c = (const unsigned char*)p;
    v.insert(v.end(), c, c + n);
}

std::string gltf_uri_name(const std::string& name) {
    constexpr char hex[] = "0123456789ABCDEF";
    std::string uri;
    uri.reserve(name.size());
    for (unsigned char c : name) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == '~') {
            uri += char(c);
        } else {
            uri += '%';
            uri += hex[c >> 4];
            uri += hex[c & 15];
        }
    }
    return uri;
}

void write_gltf_file(const MeshData& mesh, MeshColorMode mode,
                     const MeshFormatSpec& spec, MeshOutputFiles& files,
                     const std::string& base, bool glb) {
    const std::string name = std::filesystem::path(base).filename().u8string();
    const std::string uri_name = glb ? std::string() : gltf_uri_name(name);
    const bool has_uv = mode == MeshColorMode::Texture;
    const bool has_c = mode == MeshColorMode::Vertex;
    const bool has_n = mesh.N.size() == mesh.V.size();
    const size_t nv = mesh.V.size(), nf = mesh.F.size();
    // 16-bit indices whenever they fit -- larger viewer compatibility (some
    // WebGL1-era viewers need an extension for 32-bit element indices), and
    // it matches the convention of the Khronos sample models.
    const bool idx16 = nv <= 65535;

    // ---- binary buffer ----
    std::vector<unsigned char> bin;
    bin.reserve(nf * (idx16 ? 6 : 12) +
                nv * (12 + (has_n ? 12 : 0) + (has_c ? 12 : 0) +
                      (has_uv ? 8 : 0)) + 64);
    struct View { size_t off, len; int target; };  // target 0 = none
    std::vector<View> views;
    auto add_view = [&](const void* p, size_t n, int target) -> int {
        pad_to_4(bin, 0);
        views.push_back({bin.size(), n, target});
        append_bytes(bin, p, n);
        return (int)views.size() - 1;
    };

    int view_idx;
    if (idx16) {
        std::vector<uint16_t> idx(nf * 3);
        for (size_t t = 0; t < nf; ++t)
            for (int k = 0; k < 3; ++k) idx[3*t + k] = (uint16_t)mesh.F[t][k];
        view_idx = add_view(idx.data(), idx.size() * 2, 34963);
    } else {
        std::vector<uint32_t> idx(nf * 3);
        for (size_t t = 0; t < nf; ++t)
            for (int k = 0; k < 3; ++k) idx[3*t + k] = (uint32_t)mesh.F[t][k];
        view_idx = add_view(idx.data(), idx.size() * 4, 34963);
    }
    int view_pos = add_view(mesh.V.data(), nv * 12, 34962);
    int view_nrm = -1, view_col = -1, view_uv = -1, view_img = -1;
    if (has_n) view_nrm = add_view(mesh.N.data(), nv * 12, 34962);
    if (has_c) {
        // COLOR_0 as float VEC3 of the LINEARIZED color (glTF colors are
        // linear) -- the most widely supported layout (what the Khronos
        // vertex-color sample uses).
        std::vector<float> col(nv * 3);
        for (size_t i = 0; i < nv; ++i)
            for (int k = 0; k < 3; ++k)
                col[3*i + k] = srgb_to_linear(mesh.C[i][k] / 255.0f);
        view_col = add_view(col.data(), col.size() * 4, 34962);
    }
    if (has_uv) view_uv = add_view(mesh.UV.data(), nv * 8, 34962);

    std::vector<unsigned char> img;
    if (has_uv && glb) {
        img = encode_tex_mem(mesh, spec);
        view_img = add_view(img.data(), img.size(), 0);
    }
    pad_to_4(bin, 0);

    // ---- POSITION min/max (required by the spec) ----
    float mn[3] = {1e30f, 1e30f, 1e30f}, mx[3] = {-1e30f, -1e30f, -1e30f};
    for (const auto& v : mesh.V)
        for (int k = 0; k < 3; ++k) {
            mn[k] = std::min(mn[k], v[k]);
            mx[k] = std::max(mx[k], v[k]);
        }
    if (nv == 0) { for (int k = 0; k < 3; ++k) mn[k] = mx[k] = 0.0f; }

    // ---- JSON ----
    std::string j;
    j.reserve(4096);
    char tmp[1024];
    auto add = [&](const char* fmt, ...) {
        va_list ap;
        va_start(ap, fmt);
        std::vsnprintf(tmp, sizeof tmp, fmt, ap);
        va_end(ap);
        j += tmp;
    };
    // Partial KHR_materials_unlit support can render baked colors white.
    j += "{\"asset\":{\"version\":\"2.0\",\"generator\":\"Spirula Studio meshing\"},";
    j += "\"scene\":0,\"scenes\":[{\"nodes\":[0]}],";
    j += "\"nodes\":[{\"mesh\":0,\"name\":";
    j += json_quote(name);
    j += "}],";

    // mesh + primitive
    j += "\"meshes\":[{\"primitives\":[{\"attributes\":{";
    int acc = 0;
    int acc_idx = acc++;
    int acc_pos = acc++;
    add("\"POSITION\":%d", acc_pos);
    int acc_nrm = -1, acc_col = -1, acc_uv = -1;
    if (has_n)  { acc_nrm = acc++; add(",\"NORMAL\":%d", acc_nrm); }
    if (has_c)  { acc_col = acc++; add(",\"COLOR_0\":%d", acc_col); }
    if (has_uv) { acc_uv = acc++; add(",\"TEXCOORD_0\":%d", acc_uv); }
    add("},\"indices\":%d,\"material\":0,\"mode\":4}]}],", acc_idx);

    // material
    j += "\"materials\":[{";
    if (has_uv)
        j += "\"pbrMetallicRoughness\":{\"baseColorTexture\":{\"index\":0},"
             "\"metallicFactor\":0,\"roughnessFactor\":1},";
    else
        j += "\"pbrMetallicRoughness\":{\"baseColorFactor\":[1,1,1,1],"
             "\"metallicFactor\":0,\"roughnessFactor\":1},";
    j += "\"doubleSided\":true}],";

    // texture / image / sampler
    if (has_uv) {
        const char* mime = spec.jpeg ? "image/jpeg" : "image/png";
        j += "\"samplers\":[{\"magFilter\":9729,\"minFilter\":9987,"
             "\"wrapS\":33071,\"wrapT\":33071}],";
        j += "\"textures\":[{\"sampler\":0,\"source\":0}],";
        if (glb)
            add("\"images\":[{\"bufferView\":%d,\"mimeType\":\"%s\"}],",
                view_img, mime);
        else {
            j += "\"images\":[{\"uri\":";
            j += json_quote(uri_name + "." + spec.tex_ext());
            j += "}],";
        }
    }

    // accessors
    j += "\"accessors\":[";
    add("{\"bufferView\":%d,\"componentType\":%d,\"count\":%zu,\"type\":\"SCALAR\"}",
        view_idx, idx16 ? 5123 : 5125, nf * 3);
    // %.17g: the validator parses JSON min/max as doubles and compares them
    // against the (float) accessor data widened to double -- 17 significant
    // digits reproduce that double exactly.
    add(",{\"bufferView\":%d,\"componentType\":5126,\"count\":%zu,\"type\":\"VEC3\","
        "\"min\":[%.17g,%.17g,%.17g],\"max\":[%.17g,%.17g,%.17g]}",
        view_pos, nv, mn[0], mn[1], mn[2], mx[0], mx[1], mx[2]);
    if (has_n)
        add(",{\"bufferView\":%d,\"componentType\":5126,\"count\":%zu,\"type\":\"VEC3\"}",
            view_nrm, nv);
    if (has_c)
        add(",{\"bufferView\":%d,\"componentType\":5126,\"count\":%zu,"
            "\"type\":\"VEC3\"}", view_col, nv);
    if (has_uv)
        add(",{\"bufferView\":%d,\"componentType\":5126,\"count\":%zu,\"type\":\"VEC2\"}",
            view_uv, nv);
    j += "],";

    // bufferViews + buffer
    j += "\"bufferViews\":[";
    for (size_t i = 0; i < views.size(); ++i) {
        add("%s{\"buffer\":0,\"byteOffset\":%zu,\"byteLength\":%zu",
            i ? "," : "", views[i].off, views[i].len);
        if (views[i].target) add(",\"target\":%d", views[i].target);
        j += "}";
    }
    j += "],";
    if (glb)
        add("\"buffers\":[{\"byteLength\":%zu}]}", bin.size());
    else {
        j += "\"buffers\":[{\"uri\":";
        j += json_quote(uri_name + ".bin");
        add(",\"byteLength\":%zu}]}", bin.size());
    }

    // ---- write ----
    if (glb) {
        while (j.size() % 4) j += ' ';
        uint32_t total = 12 + 8 + (uint32_t)j.size() + 8 + (uint32_t)bin.size();
        std::ostream& f = files.add(base + ".glb");
        uint32_t hdr[3] = {0x46546C67u, 2u, total};
        f.write((const char*)hdr, 12);
        uint32_t jc[2] = {(uint32_t)j.size(), 0x4E4F534Au};
        f.write((const char*)jc, 8);
        f.write(j.data(), j.size());
        uint32_t bc[2] = {(uint32_t)bin.size(), 0x004E4942u};
        f.write((const char*)bc, 8);
        f.write((const char*)bin.data(), bin.size());
    } else {
        files.add(base + ".gltf") << j;
        files.add(base + ".bin").write((const char*)bin.data(), bin.size());
        if (has_uv) write_tex_file(mesh, spec, files, base + "." + spec.tex_ext());
    }
}

} // namespace


// ---------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------

MeshFormatSpec parse_one_mesh_format(const std::string& token) {
    std::string s = token;
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return (char)std::tolower(c); });
    if (!s.empty() && s[0] == '.') s.erase(s.begin());

    MeshFormatSpec spec;
    std::string enc;
    size_t plus = s.find('+');
    if (plus != std::string::npos) {
        enc = s.substr(plus + 1);
        s.resize(plus);
    }
    if (s != "ply" && s != "obj" && s != "gltf" && s != "glb" && s != "stl")
        fail("unknown mesh format '" + token + "' (expected ply, obj, gltf, "
             "glb or stl, optionally with +png / +jpg / +jpeg<quality>)");
    spec.fmt = s;
    if (enc.empty()) return spec;                       // default: PNG

    // split the encoding into name + optional quality digits
    size_t d = enc.find_first_of("0123456789");
    std::string ename = enc.substr(0, d);
    std::string digits = d == std::string::npos ? "" : enc.substr(d);
    if (ename == "png") {
        if (!digits.empty())
            fail("'" + token + "': png takes no quality value");
    } else if (ename == "jpg" || ename == "jpeg") {
        spec.jpeg = true;
        if (!digits.empty()) {
            try { spec.quality = std::stoi(digits); } catch (...) { spec.quality = 0; }
            if (spec.quality < 1 || spec.quality > 100)
                fail("'" + token + "': JPEG quality must be in 1..100");
        }
    } else {
        fail("'" + token + "': unknown texture encoding '+" + enc +
             "' (expected +png, +jpg, or +jpeg<quality>)");
    }
    return spec;
}

std::vector<MeshFormatSpec> parse_mesh_formats(const std::string& csv) {
    std::vector<MeshFormatSpec> out;
    size_t pos = 0;
    while (pos <= csv.size()) {
        size_t comma = csv.find(',', pos);
        std::string tok = csv.substr(
            pos, comma == std::string::npos ? std::string::npos : comma - pos);
        // trim
        while (!tok.empty() && std::isspace((unsigned char)tok.front())) tok.erase(tok.begin());
        while (!tok.empty() && std::isspace((unsigned char)tok.back())) tok.pop_back();
        if (!tok.empty()) {
            MeshFormatSpec spec = parse_one_mesh_format(tok);
            for (const auto& o : out)
                if (o.fmt == spec.fmt)
                    fail("format '" + spec.fmt + "' requested more than once "
                         "(the outputs would overwrite each other)");
            out.push_back(std::move(spec));
        }
        if (comma == std::string::npos) break;
        pos = comma + 1;
    }
    return out;
}

std::string check_export_support(const MeshFormatSpec& spec, MeshColorMode mode) {
    if (spec.fmt == "ply" && mode == MeshColorMode::Texture)
        return "PLY does not support textured meshes; use vertex color "
               "(or export OBJ/GLTF/GLB)";
    if (spec.fmt == "obj" && mode == MeshColorMode::Vertex)
        return "OBJ has no standard per-vertex color; use a texture "
               "(or export PLY/GLTF/GLB)";
    if (spec.fmt == "stl" && mode != MeshColorMode::None)
        return "STL carries no color at all; use no color "
               "(or export PLY/OBJ/GLTF/GLB)";
    if (spec.jpeg && mode != MeshColorMode::Texture)
        return "'" + spec.token() + "': a texture encoding was given but the "
               "color mode is not 'texture'";
    return "";
}

const char* mesh_color_token(MeshColorMode mode) {
    switch (mode) {
        case MeshColorMode::None:    return "none";
        case MeshColorMode::Texture: return "texture";
        default:                     return "vertex";
    }
}

bool parse_mesh_color(const std::string& token, MeshColorMode& out) {
    std::string s = token;
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return (char)std::tolower(c); });
    for (int i = 0; i < kNumMeshColorModes; ++i)
        if (s == mesh_color_token((MeshColorMode)i)) {
            out = (MeshColorMode)i;
            return true;
        }
    return false;
}

std::vector<MeshColorMode> parse_mesh_colors(const std::string& csv) {
    std::vector<MeshColorMode> out;
    size_t pos = 0;
    while (pos <= csv.size()) {
        const size_t comma = csv.find(',', pos);
        std::string tok = csv.substr(
            pos, comma == std::string::npos ? std::string::npos : comma - pos);
        while (!tok.empty() && std::isspace((unsigned char)tok.front())) tok.erase(tok.begin());
        while (!tok.empty() && std::isspace((unsigned char)tok.back())) tok.pop_back();
        if (!tok.empty()) {
            MeshColorMode m;
            if (!parse_mesh_color(tok, m))
                fail("unknown color mode '" + tok +
                     "' (expected none, vertex or texture)");
            for (MeshColorMode o : out)
                if (o == m)
                    fail("color mode '" + tok + "' requested more than once");
            out.push_back(m);
        }
        if (comma == std::string::npos) break;
        pos = comma + 1;
    }
    return out;
}

std::string mesh_output_strip_ext(const std::string& path) {
    for (const char* ext : {".ply", ".obj", ".gltf", ".glb", ".stl"}) {
        const size_t n = std::strlen(ext);
        if (path.size() > n && path.compare(path.size() - n, n, ext) == 0)
            return path.substr(0, path.size() - n);
    }
    return path;
}

std::string mesh_output_base(const std::string& base_path, MeshColorMode mode,
                             int num_modes) {
    if (num_modes <= 1) return base_path;
    switch (mode) {
        case MeshColorMode::None:    return base_path + "_nocolor";
        case MeshColorMode::Texture: return base_path + "_textured";
        default:                     return base_path + "_vertexcolor";
    }
}

std::vector<MeshOutputRequest> plan_mesh_outputs(
    const std::vector<MeshFormatSpec>& specs,
    const std::vector<MeshColorMode>& modes, const std::string& base_path,
    std::vector<std::string>* dropped) {
    // Which modes survive is what decides whether the names need a suffix, so
    // the pairs are collected first and the paths only afterwards.
    std::vector<MeshOutputRequest> out;
    std::vector<MeshColorMode> kept;
    for (MeshColorMode mode : modes) {
        bool any = false;
        for (const MeshFormatSpec& spec : specs) {
            const std::string err = check_export_support(spec, mode);
            if (!err.empty()) {
                if (dropped)
                    dropped->push_back(spec.token() + " + " +
                                       mesh_color_token(mode) + ": " + err);
                continue;
            }
            MeshOutputRequest r;
            r.spec = spec;
            r.mode = mode;
            out.push_back(std::move(r));
            any = true;
        }
        if (any) kept.push_back(mode);
    }
    for (MeshOutputRequest& r : out)
        r.base = mesh_output_base(base_path, r.mode, (int)kept.size());
    return out;
}

std::vector<std::string> mesh_output_paths(const MeshFormatSpec& spec,
                                           MeshColorMode mode,
                                           const std::string& base_path) {
    const bool tex = mode == MeshColorMode::Texture;
    std::vector<std::string> out;
    out.push_back(base_path + "." + spec.fmt);
    if (spec.fmt == "obj" && tex) {
        out.push_back(base_path + ".mtl");
        out.push_back(base_path + "." + spec.tex_ext());
    } else if (spec.fmt == "gltf") {
        out.push_back(base_path + ".bin");
        if (tex) out.push_back(base_path + "." + spec.tex_ext());
    }
    return out;
}

std::string check_mesh_outputs_safe(const std::vector<MeshOutputRequest>& outputs,
                                    const std::vector<std::string>& inputs) {
    std::error_code ec;
    auto same = [&](const std::string& a, const std::string& b) {
        if (a == b) return true;
        if (!std::filesystem::exists(a, ec) ||
            !std::filesystem::exists(b, ec))
            return std::filesystem::weakly_canonical(a, ec) ==
                   std::filesystem::weakly_canonical(b, ec);
        return std::filesystem::equivalent(a, b, ec) && !ec;
    };
    for (const MeshOutputRequest& req : outputs)
        for (const std::string& o : mesh_output_paths(req.spec, req.mode, req.base))
            for (const std::string& in : inputs) {
                if (in.empty()) continue;
                if (same(o, in))
                    return "refusing to write " + o +
                           ": that is this run's own input. Pass a different "
                           "--output.";
            }
    return "";
}

void write_mesh(const MeshData& mesh, MeshColorMode mode,
                const MeshFormatSpec& spec, const std::string& base_path,
                bool verbose) {
    std::string err = check_export_support(spec, mode);
    if (!err.empty()) fail(err);
    check_mesh(mesh, mode);
    ensure_parent_dirs(base_path);

    const std::string& fmt = spec.fmt;
    MeshOutputFiles files;
    if (fmt == "ply")       write_ply_file(mesh, mode, files, base_path);
    else if (fmt == "obj")  write_obj_file(mesh, mode, spec, files, base_path);
    else if (fmt == "stl")  write_stl_file(mesh, files, base_path);
    else                    write_gltf_file(mesh, mode, spec, files, base_path, fmt != "gltf");
    files.publish();

    if (verbose) {
        std::string extra;
        if (fmt == "obj" && mode == MeshColorMode::Texture)
            extra = std::string(" (+ .mtl, .") + spec.tex_ext() + ")";
        else if (fmt == "gltf")
            extra = mode == MeshColorMode::Texture
                ? std::string(" (+ .bin, .") + spec.tex_ext() + ")"
                : std::string(" (+ .bin)");
        mlog::out(mlog::Stage::Wrote, mmsg::wrote_file,
                  {base_path + "." + fmt + extra, (long long)mesh.V.size(),
                   (long long)mesh.F.size()});
    }
}

void compute_vertex_normals(MeshData& mesh) {
    const size_t nv = mesh.V.size();
    mesh.N.assign(nv, {0.f, 0.f, 0.f});
    for (const auto& t : mesh.F) {
        const auto& a = mesh.V[t[0]];
        const auto& b = mesh.V[t[1]];
        const auto& c = mesh.V[t[2]];
        float e1[3] = {b[0]-a[0], b[1]-a[1], b[2]-a[2]};
        float e2[3] = {c[0]-a[0], c[1]-a[1], c[2]-a[2]};
        // cross product = 2*area-weighted face normal
        float n[3] = {e1[1]*e2[2] - e1[2]*e2[1],
                      e1[2]*e2[0] - e1[0]*e2[2],
                      e1[0]*e2[1] - e1[1]*e2[0]};
        for (int k = 0; k < 3; ++k) {
            mesh.N[t[k]][0] += n[0];
            mesh.N[t[k]][1] += n[1];
            mesh.N[t[k]][2] += n[2];
        }
    }
    for (auto& n : mesh.N) {
        float l = std::sqrt(n[0]*n[0] + n[1]*n[1] + n[2]*n[2]);
        if (l > 1e-20f) { n[0] /= l; n[1] /= l; n[2] /= l; }
        else            { n[0] = 0.f; n[1] = 0.f; n[2] = 1.f; }
    }
}


} // namespace meshing
