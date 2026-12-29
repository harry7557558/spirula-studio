#pragma once

#include "cluster/jobs/Jobs.h"
#include "cluster/store/ManifestPaths.h"

namespace spirula::cluster {

std::vector<std::string> partition_args(const std::filesystem::path& exe, const TaskSpec& task,
    const ChildPaths& child, const ManifestPaths& files);
Manifest partition_outputs(const TaskSpec& task, const std::filesystem::path& output,
    HashLedger& hashes, bool received = false);

}  // namespace spirula::cluster
