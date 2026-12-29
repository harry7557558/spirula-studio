#pragma once

#include "app/cluster/Training.h"

#include <optional>
#include <set>

namespace spirula::cluster {

struct Product {
    TaskKind kind;
    Manifest files;
    ProbeTable probes;
    std::set<std::string> registered;
    std::int64_t merged_splats = 0;
    std::uint32_t match_parts = 0;
    std::size_t match_pairs = 0;
};

struct Capture {
    Manifest files;
    ProbeTable probes;
    std::vector<std::string> dependencies;
};

void native_capture_child(const char* action, const std::filesystem::path& input, const std::filesystem::path& output);
Capture prepare_capture(PreparedJob& job, const JsonValue& options, const std::string& id,
    const std::filesystem::path& root, const std::filesystem::path& work, HashLedger& hashes);
Product read_product(TaskKind kind, const std::filesystem::path& directory, Manifest files);
void publish_dataset(const PreparedJob& job, const std::filesystem::path& work,
                     const std::vector<TaskResult>& results, const JobScheduler& scheduler, Store& cache);
// A partial reconstruction can leave a planned geometry piece empty.
// On successful shard binding, match_work receives the exact number of assigned pairs.
std::optional<TaskSpec> bind_capture(TaskSpec task, const BlobFiles& sources, const std::filesystem::path& work,
                                     const std::vector<std::shared_ptr<const Product>>& products,
                                     double* match_work = nullptr);
std::string_view rate_capability(const TaskSpec& task);
Requirements capture_requirements(TaskKind kind, const Manifest& files);
Requirements prepared_training_requirements(const Manifest& inputs, const ProbeTable& facts,
                                           const std::filesystem::path& config, std::int64_t merged_splats);
JsonValue stage_options(const std::filesystem::path& file);
Manifest capture_outputs(const TaskSpec& task, const JsonValue& options,
                         const std::filesystem::path& output, HashLedger& hashes);

}  // namespace spirula::cluster
