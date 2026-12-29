#include "cluster/training/BenchmarkJobs.h"
#include "cluster/training/BenchProbe.h"
#include "cluster/TrainControl.h"

namespace spirula::cluster {

void benchmark_child(const std::string& capability, const std::string& device) {
    TrainControl control;
    const auto out = std::filesystem::current_path();
    if (!control || out.filename() != "outputs" || device.empty())
        throw std::invalid_argument("expected a local benchmark worker");
    run_benchmark(capability, out.parent_path() / "inputs", out, device);
}

}  // namespace spirula::cluster
