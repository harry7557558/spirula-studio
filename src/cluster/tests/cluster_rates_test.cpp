#include "cluster/jobs/Rates.h"
#include "core/AtomicFile.h"

#include <cstdio>
#include <stdexcept>

using namespace spirula::cluster;
namespace fs = std::filesystem;

int main() try {
    struct Temp {
        fs::path root = spirula::reserve_file_directory(fs::temp_directory_path() / "spirula-cluster-rates");
        ~Temp() { std::error_code ec; fs::remove_all(root, ec); }
    } tmp;
    const auto file = tmp.root / "speeds.json";
    Inventory info;
    info.resources.id = "worker";
    info.gpu_uuids = {"GPU-a", "GPU-b"};
    info.gpu_drivers = {"one", "two"};
    {
        Rates rates(file, "A");
        rates.record(info, "train", 0, 123);
        rates.record(info, "train", 1, 456);
        rates.record(info, "network", {}, 123456);
        rates.record(info, "train", 0, 789);
    }
    Rates rates(file, "A");
    if (rates.speed(info, "train", 0) != 789 || rates.speed(info, "train", 1) != 456 ||
        rates.speed(info, "network", {}) != 123456 || rates.speed(info, "mesh", 1))
        throw std::runtime_error("lost or misapplied a per-GPU speed after restart");
    if (Rates(file, "B").speed(info, "train", 0)) throw std::runtime_error("used a stale build measurement");
    info.gpu_drivers[1] = "new";
    if (rates.speed(info, "train", 1) || rates.speed(info, "network", {}) || !rates.speed(info, "train", 0))
        throw std::runtime_error("wrong driver invalidation");
    info.gpu_uuids[0] = "replacement";
    if (rates.speed(info, "train", 0)) throw std::runtime_error("applied a different GPU's rate");
    rates.forget("worker");
    if (!Rates(file, "A").results("worker").empty()) throw std::runtime_error("forgotten machine retained speeds");
    return 0;
} catch (const std::exception& e) {
    std::fprintf(stderr, "%s\n", e.what());
    return 1;
}
