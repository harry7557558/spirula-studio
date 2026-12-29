#pragma once

#include "cluster/Protocol.h"
#include "cluster/Task.h"

#include <array>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace spirula::cluster {

enum class Action {
    Host, StopHost, Code, Find, Join, Leave, Nodes, Limits, Pause, Resume, Remove,
    Benchmark, Preview, Run, Status, Cancel, Models, Cache
};

enum class Benchmark { Network, Disk, Train, Extract, Match, Geometry, Mask, Mesh };

inline constexpr std::array<const char*, 8> kBenchmarkNames{
    "network", "disk", "train", "extract", "match", "geometry", "mask", "mesh"};
inline constexpr std::array<Benchmark, 3> kRecommendedBenchmarks{
    Benchmark::Network, Benchmark::Disk, Benchmark::Train};

struct Limits {
    std::optional<std::uint64_t> disk_bytes, ram_bytes;
    std::optional<unsigned> cores;
    std::optional<std::vector<unsigned>> gpus;
};

// Local profile API only. Job paths and pairing input never enter a task spec.
struct Request {
    Action action;
    Endpoint endpoint;
    std::string name, code, job_id;
    std::vector<std::string> nodes;
    std::vector<Benchmark> benchmarks;
    Limits limits;
    std::filesystem::path job_file;
    bool all = false;
    bool clear_cache = false;
    bool mixed_gpus = false;
};

struct Reply {
    bool ok = false;
    std::string error;
    JsonValue data;
};

class Controller {
public:
    Controller(std::filesystem::path profile, std::filesystem::path executable, std::string revision,
               std::filesystem::path storage);
    ~Controller();
    Controller(const Controller&) = delete;
    Controller& operator=(const Controller&) = delete;

    Reply execute(const Request& request);
    bool hosting() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

}  // namespace spirula::cluster
