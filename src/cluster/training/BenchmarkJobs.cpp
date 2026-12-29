#include "cluster/training/BenchmarkJobs.h"

#include "app/OwnWeights.h"
#include "cluster/jobs/JobFiles.h"
#include "cluster/jobs/TaskFields.h"
#include "cluster/training/Models.h"
#include "core/BufferedFile.h"
#include "core/HashLedger.h"
#include "core/Sha256.h"
#include "data/JsonWrite.h"

#include <algorithm>
#include <cmath>
#include <set>

namespace spirula::cluster {
namespace {
namespace fs = std::filesystem;
using namespace jobs_detail;
using Type = JsonValue::Type;
constexpr std::uint64_t MiB = 1ULL << 20;

const char* name(Benchmark kind) {
    return kBenchmarkNames.at(static_cast<std::size_t>(kind));
}

std::string weights(Benchmark kind) {
    if (kind == Benchmark::Geometry) return "moge2-vitb";
    if (kind != Benchmark::Mask) return {};
    if (!app::own_weights_path("sam3-q4_0").empty()) return "sam3-q4_0";
    if (!app::own_weights_path("sam3-f16").empty()) return "sam3-f16";
    throw std::invalid_argument("select SAM 3 weights on the coordinator to benchmark masking");
}
}  // namespace

const std::string& benchmark_capability(const TaskSpec& task) {
    const auto& capability = field(task.settings, "capability", Type::String).str;
    if (task.needs.gpu) check_fields(task.settings, {"capability", "target", "device"});
    else check_fields(task.settings, {"capability", "target"});
    return capability;
}

Requirements benchmark_requirements(const std::string& capability, const Manifest& inputs) {
    const bool model = capability == "geometry" || capability == "mask";
    if (inputs.size() != (model ? 1u : 0u)) throw std::invalid_argument("unexpected benchmark inputs");
    std::uint64_t disk = 64 * MiB;
    if (model) {
        const auto& file = inputs.front();
        if (file.role != FileRole::Model || file.path.rfind("models/", 0) || file.path.find('/', 7) != std::string::npos ||
            !file.blob.size || file.blob.size > 8ULL * 1024 * MiB) throw std::invalid_argument("invalid benchmark weights");
        disk += file.blob.size * 2;
    }
    if (capability == "network" || capability == "disk") return {disk, 128 * MiB, 0, 1, false};
    return {disk + 512 * MiB, (model ? 4096 : 2048) * MiB, (model ? 4096 : 1024) * MiB, 1, true};
}

PreparedJob prepare_benchmarks(const std::vector<Benchmark>& selection, const std::vector<NodeResources>& targets,
                               const std::string& id, const fs::path& work, HashLedger& hashes) {
    PreparedJob job;
    job.output = work / "measurements";
    if (targets.empty()) throw std::invalid_argument("no online machines selected for benchmarking");
    std::set<Benchmark> seen;
    const auto add = [&](Benchmark kind) {
        if (!seen.insert(kind).second) throw std::invalid_argument("duplicate benchmark selection");
        const std::string capability = name(kind);
        Manifest inputs;
        const auto model = weights(kind);
        if (!model.empty()) append_models(model_files(model), inputs, job.inputs, hashes);
        const auto table = register_bytes(job.inputs, work / (capability + ".manifest"), encode_manifest(inputs));
        const auto needs = benchmark_requirements(capability, inputs);
        for (std::size_t i = 0; i < targets.size(); ++i) {
            const auto& node = targets[i];
            const auto before = job.graph.size();
            for (std::size_t g = 0; g < (needs.gpu ? node.gpu_vram.size() : 1); ++g) {
                if (needs.gpu && !node.gpu_vram[g]) continue;
                auto label = "n" + std::to_string(i) + "_" + capability;
                JsonWriter settings(false);
                settings.object().field("capability", capability).field("target", int(i));
                if (needs.gpu) {
                    label += "_g" + std::to_string(g);
                    settings.field("device", int(g));
                }
                job.graph.push_back({{{id, label, 1}, TaskKind::Benchmark, table, {}, needs,
                                      json_parse(settings.end().str())}, {}, 1});
            }
            if (job.graph.size() == before) throw std::invalid_argument(node.id + ": no enabled GPU for " + capability);
        }
    };
    if (selection.empty()) for (auto kind : kRecommendedBenchmarks) add(kind);
    else for (auto kind : selection) add(kind);
    hashes.save();
    return job;
}

const Blob& network_sample() {
    static const Blob sample = [] {
        std::array<std::uint8_t, 4096> zeros{};
        Sha256 digest;
        for (std::size_t at = 0; at < kChunkBytes; at += zeros.size()) digest.update(zeros.data(), zeros.size());
        return Blob{digest.hex(), kChunkBytes};
    }();
    return sample;
}

void measure_io(const std::string& capability, const fs::path& output, const Fetch& fetch) {
    using Clock = std::chrono::steady_clock;
    std::vector<char> buffer(kFileBufferBytes);
    if (capability == "network") (void)network_sample();
    const auto start = Clock::now();
    if (capability == "network") {
        for (std::size_t at = 0; at < buffer.size(); at += kChunkBytes)
            if (fetch(network_sample(), 0, buffer.data() + at, kChunkBytes) != kChunkBytes)
                throw std::runtime_error("benchmark transfer interrupted");
    } else {
        const auto file = output.parent_path() / "disk-probe";
        std::ofstream out(file, std::ios::binary);
        out.write(buffer.data(), buffer.size());
        out.close();
        if (!out) throw std::runtime_error("benchmark write failed");
        std::ifstream in(file, std::ios::binary);
        if (!in.read(buffer.data(), buffer.size())) throw std::runtime_error("benchmark read failed");
        in.close();
        fs::remove(file);
    }
    const auto seconds = std::chrono::duration<double>(Clock::now() - start).count();
    const auto bytes = buffer.size() * (capability == "disk" ? 2 : 1);
    atomic_text(output / "measurement.json", JsonWriter(false).object().field("capability", capability)
        .field("seconds", seconds).field("work", double(bytes)).end().str());
}

double measured_rate(const fs::path& output, const std::string& capability) {
    const auto value = parse_record(read_small(output / "measurement.json", 4096), 4096);
    check_fields(value, {"capability", "seconds", "work"});
    const auto seconds = field(value, "seconds", Type::Number).num;
    const auto work = field(value, "work", Type::Number).num;
    if (field(value, "capability", Type::String).str != capability || !(seconds > 0) || !(work > 0) ||
        !std::isfinite(work / seconds) || work / seconds <= 0) throw std::invalid_argument("invalid benchmark result");
    return work / seconds;
}

}  // namespace spirula::cluster
