#include "cluster/training/MeshJobs.h"

#ifdef SS_TOOL_MESH
#include "checkpoint/SplatPly.h"
#include "cluster/jobs/JobFiles.h"
#include "cluster/jobs/TaskFields.h"
#include "cluster/store/ManifestPaths.h"
#include "cluster/store/PathSafety.h"
#include "core/Ascii.h"
#include "core/HashLedger.h"
#include "mesh/MeshImport.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <fstream>
#include <limits>
#include <sstream>
#endif

namespace spirula::cluster {
#ifdef SS_TOOL_MESH
namespace {
namespace fs = std::filesystem;
using namespace jobs_detail;
using Type = JsonValue::Type;
constexpr char checkpoint_name[] = "splat.ply";
constexpr std::uint64_t KiB = 1ULL << 10;
constexpr std::uint64_t GiB = 1ULL << 30;
constexpr std::size_t header_limit = 64 * KiB;

bool mesh_format(std::string_view format) {
    return format == "ply" || format == "obj" || format == "glb";
}

const std::string& task_format(const TaskSpec& task) {
    check_fields(task.settings, {"checkpoint", "format"});
    const auto& format = field(task.settings, "format", Type::String).str;
    if (task.kind != TaskKind::Mesh || task.attempt.task != "mesh" || task.probes || !task.needs.gpu ||
        field(task.settings, "checkpoint", Type::String).str != checkpoint_name || !mesh_format(format))
        throw std::invalid_argument("invalid standalone mesh task");
    return format;
}

const Blob& mesh_input(const Manifest& inputs) {
    if (inputs.size() != 1 || inputs.front().path != checkpoint_name ||
        inputs.front().role != FileRole::Startup || !inputs.front().blob.size)
        throw std::invalid_argument("mesh requires exactly one nonempty Startup input named splat.ply");
    validate_blob(inputs.front().blob);
    return inputs.front().blob;
}

bool below(const fs::path& root, const fs::path& path) {
    auto at = path.begin();
    for (const auto& part : root) {
        if (part.empty()) break; // Ignore a trailing separator.
        if (at == path.end()) return false;
#ifdef _WIN32
        if (CompareStringOrdinal(part.c_str(), -1, at->c_str(), -1, TRUE) != CSTR_EQUAL) return false;
#else
        if (part != *at) return false;
#endif
        ++at;
    }
    return true;
}

// Bound metadata before the native reader, which owns all vertex parsing.
// The output face count also catches triangles its permissive reader drops.
std::uint64_t ply_faces(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    std::array<char, header_limit> bytes;
    in.read(bytes.data(), bytes.size());
    std::string_view rest(bytes.data(), static_cast<std::size_t>(in.gcount()));
    std::optional<std::uint64_t> faces;
    bool first = true;
    for (auto end = rest.find('\n'); end != std::string_view::npos; end = rest.find('\n')) {
        auto line = rest.substr(0, end);
        rest.remove_prefix(end + 1);
        if (!line.empty() && line.back() == '\r') line.remove_suffix(1);
        if (first) {
            if (line != "ply") break;
            first = false;
        } else if (line == "end_header") return faces.value_or(0);
        else if (line.find("element") != std::string_view::npos) {
            std::istringstream row{std::string(line)};
            std::string keyword, name, token;
            row >> keyword >> name;
            if (keyword != "element" || name != "face") continue;
            std::uint64_t count = 0;
            row >> token;
            const auto last = token.data() + token.size();
            const auto parsed = std::from_chars(token.data(), last, count);
            if (faces || parsed.ec != std::errc{} || parsed.ptr != last || (row >> keyword)) break;
            faces = count;
        }
    }
    throw std::invalid_argument("invalid or oversized mesh PLY header");
}

Requirements checked_requirements(const Manifest& inputs, const fs::path& ply, std::uint64_t& count) {
    const auto size = mesh_input(inputs).size;
    if (!fs::is_regular_file(detail::plain_status(ply)) || fs::file_size(ply) != size || ply_faces(ply))
        throw std::invalid_argument("mesh input must match its manifest and be a splat PLY, not a mesh");
    const auto name = ply.string();
    const auto splats = splat_ply_shape(name).num;
    if (splats <= 0 || splats > (std::numeric_limits<int>::max)())
        throw std::invalid_argument("mesh splat count is out of range");
    count = static_cast<std::uint64_t>(splats);
    // The signed-int count limit bounds RAM, VRAM and the fixed disk overhead.
    const auto disk_overhead = GiB / 4 + KiB * count;
    if (size > ((std::numeric_limits<std::uint64_t>::max)() - disk_overhead) / 2)
        throw std::invalid_argument("mesh input exceeds the disk budget range");
    const auto finite = [](const auto& values) {
        return std::all_of(values.begin(), values.end(), [](float x) { return std::isfinite(x); });
    };
    read_splat_ply_chunks(name, 16384, [&](const SplatCloud& rows, std::int64_t, std::int64_t total) {
        if (total != splats || !finite(rows.means) || !finite(rows.quats) || !finite(rows.scales) ||
            !finite(rows.opacities) || !finite(rows.features_dc))
            throw std::invalid_argument("invalid mesh splat data");
    }, false);
    return {disk_overhead + 2 * size, 2 * GiB + 3 * KiB * count, GiB + 2 * KiB * count, 2, true};
}

std::uint64_t obj_faces(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    char line[4096]; // Native OBJ rows contain one vertex, normal, or triangle.
    std::uint64_t faces = 0;
    while (in.getline(line, sizeof line)) {
        std::istringstream row(line);
        std::string key;
        row >> key;
        if (key == "mtllib") throw std::invalid_argument("mesh OBJ must not reference a material library");
        if (key == "v" || key == "vn") {
            float x, y, z;
            if (!(row >> x >> y >> z) || !std::isfinite(x) || !std::isfinite(y) || !std::isfinite(z))
                throw std::invalid_argument("invalid mesh OBJ vertex or normal");
        } else if (key == "f") {
            std::string a, b, c, extra;
            if (!(row >> a >> b >> c) || (row >> extra)) throw std::invalid_argument("invalid mesh OBJ triangle");
            ++faces;
        }
    }
    if (!in.eof() || in.bad()) throw std::invalid_argument("cannot read mesh OBJ");
    return faces;
}

std::uint32_t glb_word(std::istream& in) {
    unsigned char b[4];
    if (!in.read(reinterpret_cast<char*>(b), sizeof b)) throw std::invalid_argument("truncated mesh GLB");
    return std::uint32_t(b[0]) | (std::uint32_t(b[1]) << 8) | (std::uint32_t(b[2]) << 16) | (std::uint32_t(b[3]) << 24);
}

std::uint64_t glb_faces(const fs::path& path, std::uint64_t size) {
    // MeshImport accepts external resources. Inspect the entire JSON chunk before
    // calling it, and require the single embedded buffer the vertex exporter writes.
    std::ifstream in(path, std::ios::binary);
    if (glb_word(in) != 0x46546c67 || glb_word(in) != 2 || glb_word(in) != size)
        throw std::invalid_argument("invalid mesh GLB header");
    const auto length = glb_word(in);
    if (size < 28 || glb_word(in) != 0x4e4f534a || !length || length % 4 ||
        length > header_limit || length > size - 28)
        throw std::invalid_argument("invalid mesh GLB JSON chunk");
    std::string json(length, '\0');
    if (!in.read(json.data(), length)) throw std::invalid_argument("truncated mesh GLB JSON chunk");
    const auto bin = glb_word(in);
    if (glb_word(in) != 0x004e4942 || !bin || bin % 4 || bin != size - 28 - length)
        throw std::invalid_argument("invalid mesh GLB binary chunk");
    const auto root = parse_record(json, header_limit);
    const auto& buffers = field(root, "buffers", Type::Array).arr;
    if (buffers.size() != 1 || root.has("images"))
        throw std::invalid_argument("mesh GLB must have one embedded buffer and no images");
    if (const auto* nodes = root.find("nodes"); nodes &&
        (!nodes->is_array() || nodes->arr.size() > 1 ||
         (!nodes->arr.empty() && nodes->arr.front().has("children"))))
        throw std::invalid_argument("mesh GLB must not contain a node hierarchy");
    check_fields(buffers.front(), {"byteLength"}); // No URI, including data URIs.
    const auto bytes = count(field(buffers.front(), "byteLength", Type::Number), bin);
    if (bin - bytes > 3) throw std::invalid_argument("mesh GLB binary length differs from its buffer");
    const auto& meshes = field(root, "meshes", Type::Array).arr;
    if (meshes.size() != 1) throw std::invalid_argument("invalid mesh GLB mesh count");
    const auto& primitives = field(meshes.front(), "primitives", Type::Array).arr;
    const auto& accessors = field(root, "accessors", Type::Array).arr;
    if (primitives.size() != 1 || accessors.empty() || accessors.size() > 4)
        throw std::invalid_argument("invalid mesh GLB primitive or accessor count");
    for (const auto& view : field(root, "bufferViews", Type::Array).arr) {
        if (view.has("byteStride")) throw std::invalid_argument("mesh GLB requires tightly packed buffers");
    }
    for (const auto& accessor : accessors) field(accessor, "bufferView", Type::Number);
    const auto& index = accessors[count(field(primitives.front(), "indices", Type::Number),
                                       static_cast<unsigned>(accessors.size() - 1))];
    const auto component = field(index, "componentType", Type::Number).num;
    if ((component != 5123 && component != 5125) || index.has("normalized") ||
        field(index, "type", Type::String).str != "SCALAR")
        throw std::invalid_argument("invalid mesh GLB index type");
    const auto indices = count(field(index, "count", Type::Number), bin / (component == 5123 ? 2 : 4));
    if (indices % 3) throw std::invalid_argument("invalid mesh GLB index count");
    return indices / 3;
}

}  // namespace

PreparedJob prepare_mesh(const JsonValue& job, const fs::path& parent, const std::string& id,
                         const fs::path& work, HashLedger& hashes) {
    validate_id(id);
    if (job.has("output")) check_fields(job, {"mesh", "output"});
    else check_fields(job, {"mesh"});
    const auto& mesh = field(job, "mesh", Type::Object);
    if (mesh.has("format")) check_fields(mesh, {"checkpoint", "format"});
    else check_fields(mesh, {"checkpoint"});
    const auto format = mesh.has("format") ? field(mesh, "format", Type::String).str : "ply";
    if (!mesh_format(format)) throw std::invalid_argument("mesh format must be ply, obj or glb");
    const auto source = resolve_path(parent, field(mesh, "checkpoint", Type::String).str);
    if (ascii_lower(source.extension().u8string()) != ".ply" || !fs::is_regular_file(detail::plain_status(source)))
        throw std::invalid_argument("mesh checkpoint must be an existing local splat PLY");
    PreparedJob result;
    result.output = parent / "cluster-results";
    if (job.has("output")) {
        const auto& output = field(job, "output", Type::String).str;
        if (output.empty() || output.find('\0') != std::string::npos)
            throw std::invalid_argument("expected a nonempty local mesh output path");
        result.output = parent / fs::u8path(output);
    }
    result.output = fs::weakly_canonical(result.output);
    const auto work_dir = fs::weakly_canonical(fs::absolute(work));
    if (below(result.output, source) || below(source, result.output) || below(work_dir, source) ||
        below(source, work_dir) || below(result.output, work_dir) || below(work_dir, result.output) ||
        (fs::exists(result.output) && !fs::is_directory(result.output)))
        throw std::invalid_argument("mesh checkpoint, output and staging overlap or output is not a directory");
    if (fs::exists(result.output) && fs::exists(detail::plain_status(resolve_path(result.output, id))))
        throw std::invalid_argument("mesh job output already exists");
    const auto size = fs::file_size(source);
    if (!size) throw std::invalid_argument("mesh checkpoint is empty");
    const auto time = fs::last_write_time(source);
    auto sha = hashes.get(source);
    Manifest inputs{{checkpoint_name, {std::move(sha), size}, 0, FileRole::Startup}};
    std::uint64_t count = 0;
    const auto needs = checked_requirements(inputs, source, count);
    if (fs::last_write_time(source) != time || fs::file_size(source) != size)
        throw std::runtime_error("mesh checkpoint changed during preparation");
    result.inputs.emplace(inputs.front().blob.sha256, source);
    fs::create_directories(work_dir);
    const auto table = resolve_path(work_dir, "mesh.manifest");
    if (fs::exists(detail::plain_status(table))) throw std::invalid_argument("mesh staging manifest already exists");
    const auto manifest = register_bytes(result.inputs, table, encode_manifest(inputs));
    auto settings = json_parse("{\"checkpoint\":\"splat.ply\",\"format\":\"" + format + "\"}");
    result.graph.push_back({{{id, "mesh", 1}, TaskKind::Mesh, manifest, {}, needs, std::move(settings)},
                            {}, std::max(1.0, double(count) / 10000.0)});
    hashes.save();
    return result;
}

Requirements mesh_requirements(const Manifest& inputs, const fs::path& ply) {
    std::uint64_t count = 0;
    return checked_requirements(inputs, ply, count);
}

std::vector<std::string> mesh_args(const fs::path& exe, const TaskSpec& task,
                                  const ChildPaths& child, const ManifestPaths& files, const std::string& device) {
    const auto& format = task_format(task);
    mesh_input(files.files());
    const auto input = files.resolve_reference(child.inputs, {}, checkpoint_name);
    // The native CLI still looks for a sibling config.json with --no-data.
    for (const auto& entry : fs::directory_iterator(child.inputs))
        if (entry.path().filename() != checkpoint_name) throw std::invalid_argument("unexpected mesh input on disk");
    const auto output = child.outputs / ("mesh." + format);
    if (fs::exists(detail::plain_status(output))) throw std::invalid_argument("mesh child output already exists");
    return {exe.u8string(), "mesh", input.u8string(), "--no-data", "--device", device,
            "--color", format == "obj" ? "none" : "vertex", "--format", format, "--output", output.u8string()};
}

Manifest mesh_outputs(const TaskSpec& task, const fs::path& directory, HashLedger& hashes) {
    const auto& format = task_format(task);
    const auto name = "mesh." + format;
    const auto path = resolve_path(directory, name);
    for (const auto& entry : fs::directory_iterator(directory))
        if (entry.path().filename() != name) throw std::invalid_argument("unexpected mesh output file or directory");
    if (!fs::is_regular_file(detail::plain_status(path))) throw std::invalid_argument("missing mesh output");
    const auto size = fs::file_size(path);
    if (!size || size > task.needs.disk_bytes) throw std::invalid_argument("empty mesh output or output exceeds disk budget");
    const auto faces = format == "ply" ? ply_faces(path) : format == "obj" ? obj_faces(path) : glb_faces(path, size);
    meshing::MeshData mesh;
    std::string error;
    if (!faces || !meshing::read_mesh(path.string(), mesh, error) || mesh.F.size() != faces ||
        !std::all_of(mesh.V.begin(), mesh.V.end(), [](const auto& v) {
            return std::all_of(v.begin(), v.end(), [](float x) { return std::isfinite(x); });
        })) throw std::invalid_argument(error.empty() ? "invalid mesh output geometry" : error);
    auto manifest = build_manifest(directory, hashes);
    if (manifest.size() != 1 || manifest.front().path != name || manifest.front().blob.size != size)
        throw std::invalid_argument("mesh output directory changed during validation");
    manifest.front().role = FileRole::Result;
    return manifest;
}
#else
namespace {
[[noreturn]] void mesh_unavailable() { throw std::invalid_argument("this build does not support mesh tasks"); }
}

PreparedJob prepare_mesh(const JsonValue&, const std::filesystem::path&, const std::string&,
                         const std::filesystem::path&, HashLedger&) { mesh_unavailable(); }
Requirements mesh_requirements(const Manifest&, const std::filesystem::path&) { mesh_unavailable(); }
std::vector<std::string> mesh_args(const std::filesystem::path&, const TaskSpec&,
    const ChildPaths&, const ManifestPaths&, const std::string&) { mesh_unavailable(); }
Manifest mesh_outputs(const TaskSpec&, const std::filesystem::path&, HashLedger&) { mesh_unavailable(); }
#endif
}  // namespace spirula::cluster
