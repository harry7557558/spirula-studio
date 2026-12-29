#pragma once

#include <filesystem>
#include <string>
#include <string_view>

namespace spirula::cluster {

// Run one generated workload in a fresh local child. On success the empty
// outputs directory receives only measurement.json; workload files stay in scratch.
void run_benchmark(std::string_view capability, const std::filesystem::path& inputs,
                   const std::filesystem::path& outputs, const std::string& device);

}  // namespace spirula::cluster
