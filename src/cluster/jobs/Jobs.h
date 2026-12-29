#pragma once

#include "cluster/Store.h"
#include "cluster/Task.h"

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <stdexcept>
#include <vector>

namespace spirula::cluster {

using JobTime = std::chrono::steady_clock::time_point;

struct TaskNode {
    TaskSpec task;
    std::vector<std::string> dependencies; // Task IDs in this job.
    double work = 1;                      // Unit shared with the node's measured speed.
    bool inputs_bound = false;
};

// Only pass authenticated, protocol-compatible peers (or the explicit local node).
// Capacity is total before subtracting this scheduler's active reservations.
struct NodeResources {
    std::string id;
    std::vector<TaskKind> capabilities;
    std::uint64_t disk_bytes = 0, ram_bytes = 0;
    unsigned cores = 0;
    std::vector<std::uint64_t> gpu_vram;
    double work_per_second = 0, bytes_per_second = 0, queue_seconds = 0;
    // Optional inventory estimate per task, defaults to the larger of manifest size and disk estimate.
    std::function<std::uint64_t(const TaskSpec&)> transfer_bytes;
    // A missing/nonpositive rate uses the node-wide or built-in estimate.
    std::function<double(const TaskSpec&, std::optional<unsigned>)> speed = {};
    std::function<bool(const TaskSpec&, std::optional<unsigned>)> allows = {};
    // Preview only: update the node forecast once a task is placed, never while scoring candidates.
    std::function<void(const TaskSpec&)> planned = {};
};

enum class PlacementReason { Unsupported, Disk, Ram, Cores, NotSelected, Excluded, CpuPolicy, Vram, GpuPolicy, Paused, Offline };
struct PlacementRefusal {
    std::string node;
    PlacementReason reason;
};
std::string placement_text(const PlacementRefusal& refusal);

struct PlacementError : std::runtime_error {
    std::string task;
    std::vector<PlacementRefusal> refusals;
    bool mixed;
    PlacementError(std::string task, std::vector<PlacementRefusal> refusals, bool mixed = false);
};

struct Assignment {
    TaskSpec task;
    std::string node;
    std::optional<unsigned> gpu_index;
    std::optional<Blob> checkpoint; // Verified stop manifest, not a local path.
    bool estimated = false;
    // Local planner metadata, not serialized. Max finish is the predicted makespan in seconds.
    double finish_seconds = 0;
    std::uint64_t transfer_bytes = 0;
    std::vector<PlacementRefusal> refusals = {};
    std::uint64_t node_disk_bytes = 0; // Preview's peak concurrent reservations on this node.
};

enum class TaskPhase { Pending, Active, Stopping, Completed, Stopped, Failed, Cancelled, Blocked, Omitted };
struct TaskStatus {
    TaskPhase phase;
    unsigned attempts;
    std::string node;
    std::optional<TaskResult> result;
    Requirements reservation{};
    bool reactivatable = false;
};

enum class Reconnect { Continue, Stop, Finished };
enum class Receipt { Published, AlreadyPublished, Stale };

class VerifiedResult {
public:
    VerifiedResult(VerifiedResult&&) noexcept = default;
    VerifiedResult& operator=(VerifiedResult&&) noexcept = default;
    Receipt verdict() const { return verdict_; }

private:
    friend class JobScheduler;
    VerifiedResult(std::shared_ptr<const void> owner, std::string node, TaskResult result)
        : owner_(std::move(owner)), node_(std::move(node)), result_(std::move(result)) {}
    std::shared_ptr<const void> owner_;
    std::string node_;
    TaskResult result_;
    DiskReservation receipt_space_;
    Receipt verdict_ = Receipt::Published;
};

// One scheduler per profile, enforced across processes by an OS file lock.
// Slow verification is outside the journal lock; publish rechecks ownership.
class JobScheduler {
public:
    JobScheduler(std::filesystem::path profile, JobTime now);
    ~JobScheduler();
    JobScheduler(const JobScheduler&) = delete;
    JobScheduler& operator=(const JobScheduler&) = delete;

    void add_job(std::vector<TaskNode> graph);
    bool bind_inputs(const TaskSpec& task, const std::string& error = {}, std::optional<double> work = {});
    void omit_geometry(const Attempt& attempt);
    std::map<std::string, std::vector<TaskNode>> registered_jobs() const;
    using Eligible = std::function<bool(const std::string& job, const std::string& node)>;
    std::vector<Assignment> dispatch(JobTime now, const std::vector<NodeResources>& nodes,
                                     const Eligible& eligible = {});
    static std::vector<Assignment> preview(const std::vector<TaskNode>& graph, const std::vector<NodeResources>& nodes);
    // Preview a proposed graph alongside this scheduler's current active reservations.
    std::vector<Assignment> preview(JobTime now, const std::vector<TaskNode>& graph,
                                    const std::vector<NodeResources>& nodes) const;
    std::optional<Assignment> active(std::string_view node, const Attempt& attempt) const;
    Reconnect reconnect(std::string_view node, const Attempt& attempt, JobTime now);
    // Only pass current attempts that have never been offered to their worker.
    void cancel(std::string_view job, const std::vector<Attempt>& unsent = {});
    bool resume(std::string_view job, std::string_view task, std::optional<Requirements> needs = {});
    std::optional<TaskStatus> status(std::string_view job, std::string_view task) const;
    VerifiedResult prepare_result(std::string_view node, const TaskResult& result,
                                  Store& store, const Fetch& fetch);
    Receipt publish_result(VerifiedResult verified);
    // Only for blobs from an acknowledged result/checkpoint. Lifetime is the job profile's.
    std::filesystem::path result_blob(const Blob& blob) const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

std::filesystem::path attempt_directory(const std::filesystem::path& root, const Attempt& attempt);

struct ChildPaths {
    std::filesystem::path inputs, outputs;
    // Strict manifest lookup, including for embedded references extracted by the caller's parser.
    std::function<std::filesystem::path(std::string_view base_directory, std::string_view reference)> input;
};
using LocalArgv = std::function<std::vector<std::string>(const TaskSpec&, const ChildPaths&)>;
using JobClock = std::function<JobTime()>;

struct ChildExit {
    Outcome outcome;
    int exit_code;
};

// Takes the exact verified manifest bytes, and invokes a locally supplied native executable.
// deadline is an optional execution timeout. User stop sends one byte then allows kStopGrace.
ChildExit run_task_child(const TaskSpec& task, std::string_view manifest_bytes,
                         const std::filesystem::path& attempt_dir, const LocalArgv& local_argv,
                         const std::atomic<bool>& stop, const JobClock& now,
                         std::optional<JobTime> deadline = std::nullopt,
                         const std::function<void(const std::string&)>& on_line = {},
                         std::uintptr_t lease = UINTPTR_MAX);

} // namespace spirula::cluster
