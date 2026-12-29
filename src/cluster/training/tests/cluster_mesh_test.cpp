#include "app/cluster/Training.h"
#include "checkpoint/SplatPly.h"
#include "cluster/store/ManifestPaths.h"
#include "cluster/training/MeshJobs.h"
#include "core/AtomicFile.h"
#include "core/HashLedger.h"
#include "data/JsonWrite.h"
#include "mesh/MeshExport.h"

#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>

namespace {
namespace fs = std::filesystem;
using namespace spirula::cluster;

void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

template<class F> void refuses(F action, std::string_view message) {
    try { action(); } catch (const std::exception&) { return; }
    throw std::runtime_error(std::string(message));
}

void put(const fs::path& path, std::string_view bytes) {
    require(spirula::write_file_atomic(path, bytes.data(), bytes.size()), "fixture write failed");
}

std::string get(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    require(bool(in), "fixture read failed");
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

struct Fixture {
    fs::path root = fs::canonical(fs::temp_directory_path());
    fs::path directory = spirula::reserve_file_directory(root / "cluster mesh test");
    spirula::HashLedger hashes{directory / "hashes"};
    unsigned submissions = 0;
    ~Fixture() { std::error_code ec; fs::remove_all(directory, ec); }

    PreparedJob prepare(std::string_view job, fs::path work = {}) {
        if (work.empty()) work = directory / ("work-" + std::to_string(++submissions));
        put(directory / "job.json", job);
        return prepare_training(directory / "job.json", "test", work, hashes);
    }
};

void check_settings(const TaskSpec& valid) {
    const auto wire = encode_task(valid);
    for (const char* invalid : {R"({"format":"ply"})", R"({"checkpoint":"splat.ply"})",
            R"({"checkpoint":"other.ply","format":"ply"})", R"({"checkpoint":"splat.ply","format":"gltf"})",
            R"({"checkpoint":"splat.ply","format":"ply","argv":[]})",
            R"({"checkpoint":"splat.ply","format":"ply","resolution":256})"}) {
        auto task = valid;
        task.settings = json_parse(invalid);
        refuses([&] { encode_task(task); }, invalid);
        auto record = json_parse(wire);
        for (auto& [key, value] : record.obj)
            if (key == "settings") value = task.settings;
        JsonWriter writer(false);
        json_write(writer, record);
        refuses([&] { decode_task(writer.str()); }, invalid);
    }
}

void placement(const PreparedJob& prepared) {
    NodeResources machine{"training-only", {TaskKind::Train}, 1ull << 40, 1ull << 40, 8, {1ull << 40}};
    try {
        JobScheduler::preview(prepared.graph, {machine});
        throw std::logic_error("unsupported machine accepted a mesh job");
    } catch (const std::runtime_error& error) {
        require(std::string_view(error.what()).find("training-only: unsupported task") != std::string_view::npos,
                "preview refused the mesh job for the wrong reason");
    }
    machine.capabilities.push_back(TaskKind::Mesh);
    const auto plan = JobScheduler::preview(prepared.graph, {machine});
    require(plan.size() == 1 && plan.front().node == machine.id && plan.front().gpu_index == 0u,
            "mesh was not placed on the capable machine's GPU");
}

void test() {
    Fixture t;
    const auto source = t.directory / "models" / "model.ply";
    fs::create_directory(source.parent_path());
    spirula::SplatCloud cloud;
    cloud.num = 3;
    cloud.means = {0, 0, 0, 1, 0, 0, 0, 1, 0};
    cloud.scales.assign(9, -1.f);
    cloud.features_dc.assign(9, 0.f);
    cloud.quats = {1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};
    cloud.opacities = {0, 0, 0};
    spirula::write_splat_ply(cloud, source.u8string());
    const auto source_bytes = get(source);
    const auto check_inputs = [&](const PreparedJob& job) {
        const auto& manifest = job.graph.front().task.manifest;
        auto files = decode_manifest(get(job.inputs.at(manifest.sha256)));
        require(files.size() == 1 && files.front().path == "splat.ply" && files.front().role == FileRole::Startup &&
                files.front().blob.size == source_bytes.size() && job.inputs.size() == 2 &&
                get(job.inputs.at(files.front().blob.sha256)) == source_bytes,
                "mesh inputs must transfer only the selected checkpoint as a startup file");
        return files;
    };

    const auto prepared = t.prepare(R"({"mesh":{"checkpoint":"models/model.ply"}})");
    require(prepared.graph.size() == 1 && prepared.output == t.directory / "cluster-results",
            "mesh preparation did not create one task with the default output directory");
    const auto& node = prepared.graph.front();
    const auto& task = node.task;
    require(task.kind == TaskKind::Mesh && task.attempt.task == "mesh" && !task.probes &&
            node.dependencies.empty() && node.work == 1, "standalone mesh graph is not runnable");
    const auto files = check_inputs(prepared);

    const ChildPaths child{t.directory / "child inputs", t.directory / "child outputs", {}};
    fs::create_directory(child.inputs);
    fs::create_directory(child.outputs);
    fs::copy_file(prepared.inputs.at(files.front().blob.sha256), child.inputs / "splat.ply");
    const ManifestPaths paths(files);
    const ChildPaths resolved{child.inputs, child.outputs, [&](std::string_view base, std::string_view ref) {
        return paths.resolve_reference(child.inputs, base, ref);
    }};
    constexpr std::uint64_t KiB = 1ull << 10, MiB = 1ull << 20, GiB = 1ull << 30;
    for (const auto& needs : {task.needs, mesh_requirements(files, child.inputs / "splat.ply")})
        require(needs.gpu && needs.cores == 2 && needs.ram_bytes == 2 * GiB + 9 * KiB &&
                needs.vram_bytes == GiB + 6 * KiB && needs.disk_bytes == 256 * MiB + 2 * source_bytes.size() + 3 * KiB,
                "mesh resource estimates ignored checkpoint size or splat count");
    auto extra = files;
    extra.push_back({"extra.ply", files.front().blob});
    refuses([&] { mesh_requirements(extra, child.inputs / "splat.ply"); }, "accepted a second mesh input");
    placement(prepared);
    check_settings(task);

    put(t.directory / "empty.ply", "");
    put(t.directory / "broken.ply", source_bytes.substr(0, source_bytes.size() - 1));
    fs::create_hard_link(source, t.directory / "linked.ply");
    refuses([&] { t.prepare(R"({"mesh":{"checkpoint":"linked.ply"}})"); }, "accepted a linked checkpoint");
    fs::remove(t.directory / "linked.ply");
    for (const char* invalid : {R"({"mesh":{}})", R"({"mesh":{"checkpoint":""}})",
            R"({"mesh":{"checkpoint":"/models/model.ply"}})", R"({"mesh":{"checkpoint":"models/../models/model.ply"}})",
            R"({"mesh":{"checkpoint":"empty.ply"}})", R"({"mesh":{"checkpoint":"broken.ply"}})",
            R"({"mesh":{"checkpoint":"models/model.ply","format":"gltf"}})",
            R"({"mesh":{"checkpoint":"models/model.ply","resolution":256}})",
            R"({"mesh":{"checkpoint":"models/model.ply"},"split_parts":2})",
            R"({"mesh":{"checkpoint":"models/model.ply"},"output":"models"})"})
        refuses([&] { t.prepare(invalid); }, invalid);
    refuses([&] {
        t.prepare(R"({"mesh":{"checkpoint":"models/model.ply"},"output":"work/results"})", t.directory / "work");
    }, "accepted output inside the staging directory");

    meshing::MeshData triangle;
    triangle.V = {{0, 0, 0}, {1, 0, 0}, {0, 1, 0}};
    triangle.F = {{0, 1, 2}};
    triangle.C = {{255, 0, 0}, {0, 255, 0}, {0, 0, 255}};
    const auto exe = t.directory / "native spirula";
    const auto base = child.outputs / "mesh";
    for (const std::string format : {"ply", "obj", "glb"}) {
        const bool obj = format == "obj";
        const auto path = child.outputs / ("mesh." + format);
        auto spec = task;
        if (format != "ply") {
            const auto custom = t.prepare(R"({"mesh":{"checkpoint":"models/model.ply","format":)" +
                                          json_quote(format) + R"(},"output":"results"})");
            require(custom.graph.size() == 1 && custom.output == t.directory / "results", "custom mesh job was not prepared");
            check_inputs(custom);
            spec = custom.graph.front().task;
        }
        spec = decode_task(encode_task(spec));
        const std::vector<std::string> expected{exe.u8string(), "mesh", (child.inputs / "splat.ply").u8string(),
            "--no-data", "--device", "1", "--color", obj ? "none" : "vertex", "--format", format,
            "--output", path.u8string()};
        require(mesh_args(exe, spec, resolved, paths, "1") == expected, "mesh command has the wrong paths or native options");
        const auto outputs = [&] { return mesh_outputs(spec, child.outputs, t.hashes); };
        refuses(outputs, "missing mesh was accepted");
        meshing::write_mesh(triangle, obj ? meshing::MeshColorMode::None : meshing::MeshColorMode::Vertex,
                            meshing::parse_one_mesh_format(format), base.u8string(), false);
        const auto result = outputs();
        require(result.size() == 1 && result.front().path == "mesh." + format &&
                result.front().role == FileRole::Result && result.front().blob.size == fs::file_size(path),
                "the native triangle did not publish as the sole mesh result");
        if (format == "ply") {
            put(child.outputs / "extra.txt", "sidecar");
            refuses(outputs, "mesh with an extra file was accepted");
            fs::remove(child.outputs / "extra.txt");
            const auto bytes = get(path);
            put(path, std::string_view(bytes).substr(0, bytes.size() - 1));
            refuses(outputs, "mesh with a truncated face was accepted");
            put(path, source_bytes);
            refuses(outputs, "PLY with vertices but no faces was accepted");
            put(path, "");
            refuses(outputs, "zero-byte mesh was accepted");
        }
        fs::remove(path);
    }
    require(get(source) == source_bytes, "preparation modified the source checkpoint");
}
}  // namespace

int main() {
    try { test(); }
    catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
    return 0;
}
