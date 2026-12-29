#pragma once

#include "cluster/Manifest.h"
#include "cluster/ProbeTable.h"

#include <functional>

namespace spirula::cluster {

// Assign View only to files that can be absent during startup.
ProbeTable probe_training_files(const std::filesystem::path& root, Manifest& files);
using Materialize = std::function<void(const ManifestEntry&)>;
std::unique_ptr<stream_input::Input> stream_dataset(const std::filesystem::path& root,
    Manifest files, ProbeTable facts, Materialize materialize);

}  // namespace spirula::cluster
