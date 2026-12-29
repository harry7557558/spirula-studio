#pragma once

#include "app/cluster/Training.h"

namespace spirula::cluster {

class ManifestPaths;

PreparedJob prepare_mesh(const JsonValue& job, const std::filesystem::path& parent,
                         const std::string& id, const std::filesystem::path& work, HashLedger& hashes);
Requirements mesh_requirements(const Manifest& inputs, const std::filesystem::path& ply);
std::vector<std::string> mesh_args(const std::filesystem::path& exe, const TaskSpec& task,
                                  const ChildPaths& child, const ManifestPaths& files, const std::string& device);
Manifest mesh_outputs(const TaskSpec& task, const std::filesystem::path& directory, HashLedger& hashes);

}  // namespace spirula::cluster
