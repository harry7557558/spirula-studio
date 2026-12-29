#pragma once

#include "cluster/Exchange.h"
#include "cluster/ProbeTable.h"

struct TrainConfig;

namespace spirula::cluster {

TrainConfig split_training_config(const std::filesystem::path& config);

bool node_owned_training_setting(std::string_view name);

struct PreparedJob {
    std::vector<TaskNode> graph;
    BlobFiles inputs;
    std::filesystem::path output;
};

PreparedJob prepare_training(const std::filesystem::path& job_file, const std::string& job_id,
    const std::filesystem::path& work, HashLedger& hashes);

Requirements resumed_requirements(const Requirements& fresh, Manifest inputs, const ProbeTable& facts,
                                  const Manifest& previous, const std::filesystem::path& portable_config);

// The config and any resume files are already materialized before this call.
std::vector<std::string> training_args(const std::filesystem::path& executable, const Assignment& assignment,
    const ChildPaths& child, const Manifest& files, const ProbeTable& facts,
    const std::filesystem::path& resume, const std::string& device, Requirements& checked_needs,
    std::uint64_t& transfer_window);
Manifest training_outputs(const std::filesystem::path& outputs, Outcome outcome, HashLedger& hashes,
                          bool received = false);
Manifest part_model(const TaskSpec& task, const std::filesystem::path& directory, const Manifest& files);
Manifest evaluation_outputs(const std::filesystem::path& directory, HashLedger& hashes, bool received = false);

}  // namespace spirula::cluster
