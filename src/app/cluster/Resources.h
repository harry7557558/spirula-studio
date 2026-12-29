#pragma once

#include "cluster/Exchange.h"
#include "cluster/ProbeTable.h"
#include "config/TrainConfig.h"

namespace spirula::cluster {

// Physical inventory and live capacity subject to the supplied scheduling limits.
Inventory machine_inventory(const std::string& name, const std::filesystem::path& storage, const Limits& limits);
std::string cluster_device(unsigned index);
std::uint64_t training_transfer_window(const TrainConfig& config, const Manifest& files);
Requirements training_requirements(const TrainConfig& config, const Manifest& files, const ProbeTable& facts);

}  // namespace spirula::cluster
