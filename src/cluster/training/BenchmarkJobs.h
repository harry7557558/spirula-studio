#pragma once

#include "app/cluster/Training.h"

namespace spirula::cluster {

PreparedJob prepare_benchmarks(const std::vector<Benchmark>& selection, const std::vector<NodeResources>& targets,
                               const std::string& id, const std::filesystem::path& work, HashLedger& hashes);
const std::string& benchmark_capability(const TaskSpec& task);
Requirements benchmark_requirements(const std::string& capability, const Manifest& inputs);
const Blob& network_sample();
void measure_io(const std::string& capability, const std::filesystem::path& output, const Fetch& fetch);
void benchmark_child(const std::string& capability, const std::string& device);
double measured_rate(const std::filesystem::path& output, const std::string& capability);

}  // namespace spirula::cluster
