#pragma once

#include "cluster/Manifest.h"
#include "data/Json.h"

#include <chrono>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace spirula::cluster {

inline constexpr unsigned kMaxAttempts = 3;
inline constexpr auto kAttemptTimeout = std::chrono::minutes(3);
inline constexpr auto kFetchTimeout = std::chrono::minutes(5);
inline constexpr auto kStopGrace = std::chrono::seconds(60);

enum class TaskKind {
    Train, Mesh, Extract, Match, Geometry, Mask, Map, PartitionSplit, PartitionMerge,
    Evaluate, Benchmark
};

struct Attempt {
    std::string job;
    std::string task;
    unsigned number = 1;
};

struct Requirements {
    std::uint64_t disk_bytes = 0, ram_bytes = 0, vram_bytes = 0;
    unsigned cores = 1;
    bool gpu = false;
};

struct TaskSpec {
    Attempt attempt;
    TaskKind kind;
    Blob manifest;
    std::optional<Blob> probes;
    Requirements needs;
    // A closed schema per kind. Paths are manifest names; never argv or local output paths.
    JsonValue settings;
};

enum class Outcome { Completed, Stopped, WorkError, InfrastructureError };

struct TaskResult {
    Attempt attempt;
    Outcome outcome;
    std::optional<Blob> manifest;
    std::string detail;
};

const char* task_kind_name(TaskKind kind);
std::string encode_task(const TaskSpec& task);
TaskSpec decode_task(std::string_view bytes);
std::string encode_result(const TaskResult& result);
TaskResult decode_result(std::string_view bytes);

}  // namespace spirula::cluster
