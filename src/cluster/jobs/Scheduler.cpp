#include "cluster/jobs/Jobs.h"
#include "cluster/jobs/JobFiles.h"
#include "cluster/net/Wire.h"
#include "cluster/jobs/TaskFields.h"

#include "core/AtomicFile.h"
#include "core/BufferedFile.h"
#include "core/FileLock.h"
#include "core/Sha256.h"
#include "data/JsonWrite.h"

#include <algorithm>
#include <cmath>
#include <fstream>
#include <limits>
#include <map>
#include <mutex>
#include <set>
#include <stdexcept>

#ifndef _WIN32
#include <fcntl.h>
#include <sys/stat.h>
#endif

namespace spirula::cluster {
namespace {

namespace fs = std::filesystem;
using namespace jobs_detail;
using Type = JsonValue::Type;
constexpr std::size_t kMaxJournalRecord = 4 * 1024 * 1024;
constexpr std::size_t kMaxManifestBytes = 64 * 1024 * 1024;

bool same(const Blob& a, const Blob& b) { return a.size == b.size && a.sha256 == b.sha256; }
bool same(const TaskResult& a, const TaskResult& b) {
    return a.outcome == b.outcome && a.detail == b.detail &&
           ((!a.manifest && !b.manifest) || (a.manifest && b.manifest && same(*a.manifest, *b.manifest)));
}
bool live(TaskPhase phase) { return phase == TaskPhase::Active || phase == TaskPhase::Stopping; }

fs::path directory(const fs::path& path) {
    fs::create_directories(path);
    return fs::canonical(path);
}

}  // namespace

namespace jobs_detail {
void sync_directory(const fs::path& path) {
#ifdef _WIN32
    // AtomicFile uses MOVEFILE_WRITE_THROUGH on this platform.
    (void)path;
#else
    const int fd = ::open(path.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0) throw fs::filesystem_error("cannot open job directory", path,
                                          std::error_code(errno, std::generic_category()));
    const int error = ::fsync(fd) == 0 ? 0 : errno;
    ::close(fd);
    if (error && error != EINVAL && error != ENOTSUP)
        throw fs::filesystem_error("cannot flush job directory", path,
                                   std::error_code(error, std::generic_category()));
#endif
}

void atomic_text(const fs::path& path, std::string_view bytes) {
    if (!write_file_atomic(path, bytes.data(), bytes.size(), {}, FileSync::BeforePublish))
        throw std::runtime_error("cannot write job receipt");
    sync_directory(path.parent_path());
}

Blob register_bytes(std::map<std::string, fs::path>& files, const fs::path& path, std::string_view bytes) {
    Sha256 hash;
    hash.update(reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size());
    Blob blob{hash.hex(), bytes.size()};
    if (files.try_emplace(blob.sha256, path).second) atomic_text(path, bytes);
    return blob;
}

std::string read_small(const fs::path& path, std::size_t limit) {
    const auto size = fs::file_size(path);
    if (size > limit) throw std::runtime_error("job file exceeds size limit");
    std::string bytes(static_cast<std::size_t>(size), '\0');
    std::ifstream in(path, std::ios::binary);
    if (!in || !in.read(bytes.data(), static_cast<std::streamsize>(bytes.size())) ||
        in.peek() != std::char_traits<char>::eof() || in.bad()) throw std::runtime_error("cannot read job file");
    return bytes;
}

// A cache hit is not proof that the promoted copy is intact.
static void copy_verified_at(const fs::path& source, const Blob& blob, const fs::path& path,
                             const fs::path& staging) {
    const auto& input = fs::exists(path) ? path : source;
    std::ifstream in(input, std::ios::binary);
    if (!in) throw std::runtime_error("cannot open result content");
    std::optional<AtomicOutputFile> out;
    if (input != path) out.emplace(path, 0, staging);
    thread_local std::vector<char> buffer(kFileBufferBytes);
    Sha256 sha;
    auto left = blob.size;
    while (left) {
        const auto count = static_cast<std::size_t>(std::min<std::uint64_t>(left, buffer.size()));
        const auto n = static_cast<std::streamsize>(count);
        if (!in.read(buffer.data(), n)) throw std::runtime_error("truncated result content");
        sha.update(reinterpret_cast<const std::uint8_t*>(buffer.data()), count);
        if (out) out->stream().write(buffer.data(), n);
        left -= count;
    }
    if (in.peek() != std::char_traits<char>::eof() || in.bad() || sha.hex() != blob.sha256)
        throw std::runtime_error("result content hash or size mismatch");
    if (out) { out->close_checked(); out->commit(FileSync::BeforePublish); }
    sync_directory(path.parent_path());
}

void copy_verified(const fs::path& source, const Blob& blob, const fs::path& path) {
    copy_verified_at(source, blob, path, {});
}

void restore_time(const fs::path& path, std::int64_t ns) {
#ifdef _WIN32
    using Time = fs::file_time_type;
    fs::last_write_time(path, Time(Time::duration(ns / 100 + 116444736000000000LL)));
#else
    timespec t[2]{{0, UTIME_OMIT}, {static_cast<time_t>(ns / 1000000000), static_cast<long>(ns % 1000000000)}};
    if (t[1].tv_nsec < 0) { --t[1].tv_sec; t[1].tv_nsec += 1000000000; }
    if (::utimensat(AT_FDCWD, path.c_str(), t, 0) != 0)
        throw fs::filesystem_error("cannot restore input timestamp", path, std::error_code(errno, std::generic_category()));
#endif
}

}  // namespace jobs_detail

namespace {

std::string validate_node(std::string_view node) {
    if (!net::detail::label_valid(node, net::detail::max_name))
        throw std::invalid_argument("invalid node identity");
    return std::string(node);
}

struct TaskState {
    explicit TaskState(TaskNode node) : spec(std::move(node)), reservation(spec.task.needs) {}
    TaskNode spec;
    Requirements reservation;
    TaskPhase phase = TaskPhase::Pending;
    bool cancelled_while_queued = false;
    unsigned attempts = 0;
    std::string node;
    std::optional<unsigned> gpu;
    std::optional<TaskResult> result;
    std::optional<Blob> checkpoint;
    std::set<std::string, std::less<>> excluded;
    JobTime deadline{}, started{};
    double predicted_seconds = 0;
    bool estimated = true;
};

struct Job {
    std::vector<TaskState> tasks;
    std::map<std::string, std::size_t, std::less<>> index;
    std::vector<std::size_t> order; // Topological, preserving submission order among roots.
};

bool valid_work(const TaskSpec& task, double work) {
    if (!std::isfinite(work) || work < 0) return false;
    if (work > 0) return true;
    // Match plan/join share the wire kind, but only the numbered shards have pair counts.
    std::string_view index = task.attempt.task;
    constexpr std::string_view prefix = "match-";
    if (task.kind != TaskKind::Match || index.substr(0, prefix.size()) != prefix) return false;
    index.remove_prefix(prefix.size());
    return !index.empty() && std::all_of(index.begin(), index.end(), [](char c) { return c >= '0' && c <= '9'; });
}

Job make_job(std::vector<TaskNode> graph) {
    if (graph.empty() || graph.size() > 1024) throw std::invalid_argument("invalid task graph size");
    Job job;
    const std::string id = graph.front().task.attempt.job;
    for (auto& node : graph) {
        encode_task(node.task);
        const auto& a = node.task.attempt;
        if (a.job != id || a.number != 1 || !valid_work(node.task, node.work) ||
            !job.index.emplace(a.task, job.tasks.size()).second)
            throw std::invalid_argument("invalid task graph node");
        job.tasks.emplace_back(std::move(node));
    }
    std::vector<std::size_t> remaining;
    std::vector<std::vector<std::size_t>> dependents(job.tasks.size());
    for (std::size_t i = 0; i < job.tasks.size(); ++i) {
        auto& deps = job.tasks[i].spec.dependencies;
        std::sort(deps.begin(), deps.end());
        if (std::adjacent_find(deps.begin(), deps.end()) != deps.end())
            throw std::invalid_argument("duplicate graph dependency");
        remaining.push_back(deps.size());
        if (deps.empty()) job.order.push_back(i);
        for (const auto& dep : deps) {
            const auto found = job.index.find(dep);
            if (found == job.index.end()) throw std::invalid_argument("unknown graph dependency");
            dependents[found->second].push_back(i);
        }
    }
    for (std::size_t i = 0; i < job.order.size(); ++i)
        for (auto next : dependents[job.order[i]])
            if (!--remaining[next]) job.order.push_back(next);
    if (job.order.size() != job.tasks.size()) throw std::invalid_argument("cyclic task graph");
    return job;
}

bool satisfied(TaskPhase phase) {
    return phase == TaskPhase::Completed || phase == TaskPhase::Omitted;
}

void update_blocked(Job& job) {
    for (auto i : job.order) {
        auto& state = job.tasks[i];
        if (state.phase != TaskPhase::Pending && state.phase != TaskPhase::Blocked) continue;
        const auto& deps = state.spec.dependencies;
        state.phase = std::any_of(deps.begin(), deps.end(), [&](const auto& dep) {
            const auto phase = job.tasks[job.index.at(dep)].phase;
            return phase == TaskPhase::Failed || phase == TaskPhase::Cancelled || phase == TaskPhase::Blocked;
        }) ? TaskPhase::Blocked : TaskPhase::Pending;
    }
}

std::string graph_record(const Job& job) {
    JsonWriter w(false);
    w.object().field("op", "add").key("graph").array();
    for (const auto& state : job.tasks) {
        const auto& node = state.spec;
        w.object().field("task", encode_task(node.task)).field_raw("work", json_number_exact(node.work))
            .key("dependencies").array();
        for (const auto& dep : node.dependencies) w.value(dep);
        w.end().end();
    }
    return w.end().end().str();
}

std::vector<TaskNode> read_graph(const JsonValue& graph) {
    std::vector<TaskNode> nodes;
    for (const auto& value : graph.arr) {
        check_fields(value, {"task", "work", "dependencies"});
        TaskNode node{decode_task(field(value, "task", Type::String).str), {}, field(value, "work", Type::Number).num};
        for (const auto& dep : field(value, "dependencies", Type::Array).arr) {
            if (dep.type != Type::String) throw std::runtime_error("invalid journal dependency");
            node.dependencies.push_back(dep.str);
        }
        nodes.push_back(std::move(node));
    }
    return nodes;
}

struct Running {
    Requirements needs;
    std::optional<unsigned> gpu;
    double finish;
    bool estimated;
    bool unknown_release = false;
};

struct Capacity {
    explicit Capacity(const NodeResources& node) : info(node) {}
    const NodeResources& info;
    std::vector<Running> running; // Latest release first.
    std::uint64_t peak_disk = 0;

    void charge(Running reservation) {
        const auto where = std::lower_bound(running.begin(), running.end(), reservation.finish,
            [](const Running& r, double finish) { return r.finish > finish; });
        running.insert(where, reservation);
    }

    double space_available(const Requirements& needs, double elapsed) const {
        auto disk = info.disk_bytes - needs.disk_bytes;
        auto ram = info.ram_bytes - needs.ram_bytes;
        auto cores = info.cores - needs.cores;
        const auto reserve = [&](const Running& r) {
            if (r.needs.disk_bytes > disk || r.needs.ram_bytes > ram || r.needs.cores > cores) return false;
            disk -= r.needs.disk_bytes;
            ram -= r.needs.ram_bytes;
            cores -= r.needs.cores;
            return true;
        };
        for (const auto& r : running)
            if (r.unknown_release && !reserve(r)) return std::numeric_limits<double>::infinity();
        // Moving backwards through known releases, the first reservation that doesn't
        // fit is the earliest event at which the remaining reservations all fit.
        for (const auto& r : running)
            if (!r.unknown_release && !reserve(r)) return r.finish;
        return elapsed;
    }

    double gpu_available(unsigned gpu, double elapsed) const {
        double ready = elapsed;
        for (const auto& r : running) {
            if (r.gpu != gpu) continue;
            if (r.unknown_release) return std::numeric_limits<double>::infinity();
            ready = std::max(ready, r.finish);
        }
        return ready;
    }

    void record_disk_peak() {
        std::uint64_t disk = 0;
        for (const auto& r : running)
            disk += std::min(r.needs.disk_bytes, (std::numeric_limits<std::uint64_t>::max)() - disk);
        peak_disk = std::max(peak_disk, disk);
    }
};

std::vector<Capacity> make_capacity(const std::vector<NodeResources>& nodes) {
    std::vector<Capacity> slots;
    slots.reserve(nodes.size());
    std::set<std::string, std::less<>> ids;
    for (const auto& node : nodes) {
        if (!ids.insert(validate_node(node.id)).second || node.gpu_vram.size() > 65535 ||
            !std::isfinite(node.queue_seconds) || node.queue_seconds < 0 ||
            !std::isfinite(node.work_per_second) || node.work_per_second < 0 ||
            !std::isfinite(node.bytes_per_second) || node.bytes_per_second < 0)
            throw std::invalid_argument("invalid node capacity");
        slots.emplace_back(node);
    }
    return slots;
}

const char* reason_text(PlacementReason reason) {
    switch (reason) {
    case PlacementReason::Unsupported: return "unsupported task";
    case PlacementReason::Disk: return "insufficient disk space";
    case PlacementReason::Ram: return "insufficient RAM";
    case PlacementReason::Cores: return "insufficient CPU cores";
    case PlacementReason::NotSelected: return "not selected for this job";
    case PlacementReason::Excluded: return "attempt previously failed on this node";
    case PlacementReason::CpuPolicy: return "CPU task rejected by placement policy";
    case PlacementReason::Vram: return "no enabled GPU with enough VRAM";
    case PlacementReason::GpuPolicy: return "eligible GPUs rejected by placement policy";
    case PlacementReason::Paused: return "paused";
    case PlacementReason::Offline: return "offline";
    }
    throw std::invalid_argument("invalid placement reason");
}

std::string placement_message(const std::string& task, const std::vector<PlacementRefusal>& refusals, bool mixed) {
    std::string message = mixed ? "no single GPU model fits all runs; allow mixed GPUs or change limits. " : "";
    message += "Cannot place " + task;
    if (refusals.empty()) message += ": selected machines are offline or paused";
    for (const auto& refusal : refusals) message += "; " + placement_text(refusal);
    return message;
}

struct Choice {
    Capacity* slot = nullptr;
    std::optional<unsigned> gpu;
    double ready = 0, finish = 0;
    std::uint64_t transfer = 0;
    bool estimated = false, can_fit = false;
    std::vector<PlacementRefusal> refusals;
};

Choice choose(std::vector<Capacity>& capacity, const TaskNode& spec, const Requirements& needs,
              double elapsed, const JobScheduler::Eligible& eligible = {},
              const std::set<std::string, std::less<>>& excluded = {}) {
    Choice best;
    const auto& task = spec.task;
    for (auto& node : capacity) {
        const auto& n = node.info;
        const auto refuse = [&](PlacementReason reason) { best.refusals.push_back({n.id, reason}); };
        if (std::find(n.capabilities.begin(), n.capabilities.end(), task.kind) == n.capabilities.end()) {
            refuse(PlacementReason::Unsupported);
            continue;
        }
        if (n.disk_bytes < needs.disk_bytes) { refuse(PlacementReason::Disk); continue; }
        if (n.ram_bytes < needs.ram_bytes) { refuse(PlacementReason::Ram); continue; }
        if (n.cores < needs.cores) { refuse(PlacementReason::Cores); continue; }
        if (eligible && !eligible(task.attempt.job, n.id)) { refuse(PlacementReason::NotSelected); continue; }
        if (excluded.count(n.id)) { refuse(PlacementReason::Excluded); continue; }

        const double space = node.space_available(needs, elapsed);
        std::optional<std::uint64_t> transfer;
        const auto consider = [&](std::optional<unsigned> gpu) {
            const double ready = gpu ? std::max(space, node.gpu_available(*gpu, elapsed)) : space;
            if (!std::isfinite(ready)) return;
            if (!transfer) transfer = n.transfer_bytes ? n.transfer_bytes(task) : std::max(task.manifest.size, needs.disk_bytes);
            double compute = 0;
            bool fallback = false;
            if (spec.work > 0) {
                double rate = n.speed ? n.speed(task, gpu) : n.work_per_second;
                fallback = !std::isfinite(rate) || rate <= 0;
                if (fallback) rate = n.work_per_second > 0 ? n.work_per_second : 1.0;
                compute = spec.work / rate;
            }
            const bool unknown_bandwidth = *transfer != 0 && n.bytes_per_second == 0;
            const double bandwidth = n.bytes_per_second > 0 ? n.bytes_per_second : 10'000'000.0;
            const double finish = std::max(ready, n.queue_seconds) + compute
                                + static_cast<double>(*transfer) / bandwidth;
            if (!std::isfinite(finish)) throw std::overflow_error("cannot estimate finish time on " + n.id);
            const bool preferred = best.slot && (n.id < best.slot->info.id ||
                (best.slot == &node && gpu && best.gpu && n.gpu_vram[*gpu] < n.gpu_vram[*best.gpu]));
            if (!best.slot || finish < best.finish ||
                (finish == best.finish && (ready < best.ready || (ready == best.ready && preferred)))) {
                best.slot = &node;
                best.gpu = gpu;
                best.ready = ready;
                best.finish = finish;
                best.transfer = *transfer;
                best.estimated = fallback || unknown_bandwidth || !n.transfer_bytes;
            }
        };

        if (!needs.gpu) {
            if (n.allows && !n.allows(task, std::nullopt)) { refuse(PlacementReason::CpuPolicy); continue; }
            best.can_fit = true;
            consider(std::nullopt);
            continue;
        }
        bool fits_vram = false, allowed = false;
        for (unsigned gpu = 0; gpu < n.gpu_vram.size(); ++gpu) {
            if (!n.gpu_vram[gpu] || n.gpu_vram[gpu] < needs.vram_bytes) continue;
            fits_vram = true;
            if (n.allows && !n.allows(task, gpu)) continue;
            allowed = true;
            consider(gpu);
        }
        if (!fits_vram) refuse(PlacementReason::Vram);
        else if (!allowed) refuse(PlacementReason::GpuPolicy);
        best.can_fit |= allowed;
    }
    return best;
}

double remaining_work(const TaskState& state, JobTime now) {
    if (state.phase == TaskPhase::Stopping || state.predicted_seconds <= 0) return 0;
    return state.predicted_seconds - std::chrono::duration<double>(now - state.started).count();
}

std::vector<Assignment> preview_plan(Job job, std::vector<Capacity>& slots) {
    std::vector<Assignment> plan;
    plan.reserve(job.tasks.size());
    std::vector<const Capacity*> placed;
    placed.reserve(job.tasks.size());
    std::vector<double> finishes(job.tasks.size(), -1);
    for (auto& slot : slots) slot.record_disk_peak();
    double elapsed = 0;
    bool elapsed_estimated = false;
    while (plan.size() < job.tasks.size()) {
        for (const auto i : job.order) {
            auto& spec = job.tasks[i].spec;
            if (finishes[i] >= 0 || std::any_of(spec.dependencies.begin(), spec.dependencies.end(), [&](const auto& dep) {
                    const double finish = finishes[job.index.at(dep)];
                    return finish < 0 || finish > elapsed;
                })) continue;
            const auto needs = spec.task.needs;
            auto choice = choose(slots, spec, needs, elapsed);
            if (!choice.can_fit) throw PlacementError(spec.task.attempt.task, std::move(choice.refusals));
            if (!choice.slot || choice.ready > elapsed) continue;
            const bool estimated = choice.estimated || elapsed_estimated;
            finishes[i] = choice.finish;
            choice.slot->charge({needs, choice.gpu, choice.finish, estimated});
            choice.slot->record_disk_peak();
            if (choice.finish == elapsed) choice.slot->running.pop_back();
            if (choice.slot->info.planned) choice.slot->info.planned(spec.task);
            placed.push_back(choice.slot);
            plan.push_back({std::move(spec.task), choice.slot->info.id, choice.gpu, {}, estimated,
                            choice.finish, choice.transfer, std::move(choice.refusals)});
        }
        if (plan.size() == job.tasks.size()) break;
        double next = std::numeric_limits<double>::infinity();
        for (const auto& slot : slots)
            if (!slot.running.empty()) next = std::min(next, slot.running.back().finish);
        elapsed = next;
        for (auto& slot : slots) {
            while (!slot.running.empty() && slot.running.back().finish <= elapsed) {
                elapsed_estimated |= slot.running.back().estimated;
                slot.running.pop_back();
            }
        }
    }
    for (std::size_t i = 0; i < plan.size(); ++i) plan[i].node_disk_bytes = placed[i]->peak_disk;
    return plan;
}

} // namespace

std::string placement_text(const PlacementRefusal& refusal) {
    return refusal.node + ": " + reason_text(refusal.reason);
}

PlacementError::PlacementError(std::string task, std::vector<PlacementRefusal> refusals, bool mixed)
    : std::runtime_error(placement_message(task, refusals, mixed)),
      task(std::move(task)), refusals(std::move(refusals)), mixed(mixed) {}

fs::path attempt_directory(const fs::path& root, const Attempt& attempt) {
    validate_attempt(attempt);
    return root / ("job-" + attempt.job) / ("task-" + attempt.task) / std::to_string(attempt.number);
}

struct JobScheduler::Impl {
    Impl(fs::path profile, JobTime now)
        : root(directory(profile / "jobs")), lock(root / "coordinator.lock"),
          journal(root / "journal.jsonl"), owner(std::make_shared<const int>(0)) {
        directory(root / "blobs");
        const auto staging = root / "blobs" / ".incoming";
        fs::remove_all(staging);
        fs::create_directory(staging);
        directory(root / "results");
        sync_directory(root.parent_path());
        sync_directory(root);
        replay(now);
    }

    fs::path root;
    FileLock lock;
    fs::path journal;
    std::shared_ptr<const void> owner;
    mutable std::mutex mutex;
    std::mutex promotion;
    std::map<std::string, Job, std::less<>> jobs;
    bool failed = false;

    TaskState* find(std::string_view job, std::string_view task) {
        const auto j = jobs.find(job);
        if (j == jobs.end()) return nullptr;
        const auto t = j->second.index.find(task);
        return t == j->second.index.end() ? nullptr : &j->second.tasks[t->second];
    }
    TaskState& at(std::string_view job, std::string_view task) {
        if (auto* state = find(job, task)) return *state;
        throw std::runtime_error("unknown journal task");
    }
    static Attempt current(const TaskState& state) {
        auto attempt = state.spec.task.attempt;
        attempt.number = state.attempts;
        return attempt;
    }
    static bool owns(const TaskState& state, std::string_view node, const Attempt& attempt) {
        return state.attempts == attempt.number && state.node == node;
    }
    fs::path receipt(const Attempt& attempt) const {
        return attempt_directory(root / "results", attempt) / "result.json";
    }
    fs::path blob_path(const Blob& blob) const { return root / "blobs" / blob.sha256; }

    void check() const {
        if (failed) throw std::runtime_error("coordinator journal requires restart after a write failure");
    }
    void append(std::string_view record) {
        check();
        if (record.empty() || record.size() > kMaxJournalRecord) throw std::invalid_argument("oversize job journal record");
        const auto create = !fs::exists(journal);
        try {
            std::ofstream out(journal, std::ios::binary | std::ios::app);
            out.exceptions(std::ios::failbit | std::ios::badbit);
            out.write(record.data(), static_cast<std::streamsize>(record.size())).put('\n');
            out.close();
            sync_file(journal);
            if (create) sync_directory(root);
        } catch (...) {
            failed = true;
            throw;
        }
    }
    void simple(const char* op, const std::string& job, const std::string& task) {
        append(JsonWriter(false).object().field("op", op).field("job", job).field("task", task).end().str());
    }
    void insert(Job job) {
        auto id = job.tasks.front().spec.task.attempt.job;
        if (!jobs.emplace(std::move(id), std::move(job)).second) throw std::invalid_argument("duplicate job ID");
    }
    static void activate(TaskState& state, unsigned attempt, std::string node,
                         std::optional<unsigned> gpu, JobTime now) {
        if (state.phase != TaskPhase::Pending || attempt != state.attempts + 1 || attempt > kMaxAttempts)
            throw std::runtime_error("invalid journal attempt transition");
        state.phase = TaskPhase::Active;
        state.attempts = attempt;
        state.node = std::move(node);
        state.gpu = gpu;
        state.started = now;
        state.deadline = now + kAttemptTimeout;
        state.predicted_seconds = 0;
        state.estimated = true;
        state.result.reset();
    }
    static void retire(TaskState& state) {
        if (!live(state.phase)) throw std::runtime_error("journal retired an inactive attempt");
        state.excluded.insert(state.node);
        state.phase = state.phase == TaskPhase::Stopping ? TaskPhase::Cancelled
            : state.attempts >= kMaxAttempts ? TaskPhase::Failed : TaskPhase::Pending;
    }
    static void apply_result(TaskState& state, TaskResult result) {
        if (!live(state.phase) || state.attempts != result.attempt.number)
            throw std::runtime_error("invalid journal result transition");
        switch (result.outcome) {
        case Outcome::Completed: state.phase = TaskPhase::Completed; break;
        case Outcome::Stopped: state.phase = TaskPhase::Stopped; break;
        case Outcome::WorkError:
            state.phase = state.phase == TaskPhase::Stopping ? TaskPhase::Cancelled : TaskPhase::Failed;
            break;
        case Outcome::InfrastructureError: retire(state); break;
        }
        state.result = std::move(result);
    }
    void recover_receipt(TaskState& state) {
        if (!live(state.phase)) return;
        const auto path = receipt(current(state));
        if (!fs::exists(path)) return;
        auto result = decode_result(read_small(path, 16 * 1024));
        const auto& a = state.spec.task.attempt;
        if (result.attempt.job != a.job || result.attempt.task != a.task || !result.manifest)
            throw std::runtime_error("invalid published job receipt");
        apply_result(state, std::move(result));
    }
    TaskState* cancellable_unsent(std::string_view id, const Attempt& attempt) {
        if (attempt.job != id) return nullptr;
        auto* state = find(id, attempt.task);
        return state && state->phase == TaskPhase::Active && state->attempts == attempt.number ? state : nullptr;
    }
    void apply_cancel(const std::string& id, const std::vector<Attempt>& unsent) {
        auto& job = jobs.at(id);
        for (auto& state : job.tasks) recover_receipt(state);
        for (const auto& attempt : unsent) {
            if (auto* state = cancellable_unsent(id, attempt)) {
                state->phase = TaskPhase::Cancelled;
                state->cancelled_while_queued = true;
            }
        }
        for (auto& state : job.tasks) {
            if (state.phase == TaskPhase::Active) state.phase = TaskPhase::Stopping;
            else if (state.phase == TaskPhase::Pending || state.phase == TaskPhase::Blocked) {
                state.phase = TaskPhase::Cancelled;
                state.cancelled_while_queued = true;
            }
        }
    }
    static bool resumable(const TaskState& state) {
        return state.phase == TaskPhase::Stopped && state.result && state.result->manifest &&
               state.attempts < kMaxAttempts;
    }
    static bool partition_train(const TaskState& state) {
        return state.spec.task.kind == TaskKind::Train && state.spec.task.settings.find("part");
    }
    static bool reactivatable(const TaskState& state) {
        const auto limit = partition_train(state) ? kMaxAttempts : 1u;
        return state.phase == TaskPhase::Cancelled && state.cancelled_while_queued && state.attempts < limit;
    }
    static void apply_resume(Job& job, TaskState& state, bool partition) {
        if (!resumable(state)) throw std::runtime_error("invalid journal resume transition");
        state.checkpoint = state.result->manifest;
        state.phase = TaskPhase::Pending;
        if (!partition) return;

        const auto depends_on = [](const TaskState& candidate, const TaskState& prerequisite) {
            const auto& deps = candidate.spec.dependencies;
            return std::binary_search(deps.begin(), deps.end(), prerequisite.spec.task.attempt.task);
        };
        const auto reactivate = [](TaskState& candidate) {
            if (reactivatable(candidate)) {
                candidate.phase = TaskPhase::Pending;
                candidate.cancelled_while_queued = false;
            }
        };
        // A merge names exactly the parts it consumes; do not restart other training in the job.
        for (auto& merge : job.tasks) {
            if (merge.spec.task.kind != TaskKind::PartitionMerge || !depends_on(merge, state)) continue;
            for (const auto& dep : merge.spec.dependencies) {
                auto& sibling = job.tasks[job.index.at(dep)];
                if (partition_train(sibling)) reactivate(sibling);
            }
            reactivate(merge);
            for (auto& evaluation : job.tasks)
                if (evaluation.spec.task.kind == TaskKind::Evaluate && depends_on(evaluation, merge))
                    reactivate(evaluation);
        }
        update_blocked(job);
    }

    static void bind(TaskState& state, const TaskSpec& ready, const std::string& error, std::optional<double> work) {
        auto& node = state.spec;
        auto& task = node.task;
        if (state.phase != TaskPhase::Pending || state.attempts || node.inputs_bound || node.dependencies.empty() ||
            task.attempt.job != ready.attempt.job || task.attempt.task != ready.attempt.task ||
            task.kind != ready.kind || ready.attempt.number != 1 ||
            (work && !valid_work(ready, *work)))
            throw std::runtime_error("invalid journal input binding");
        if (work) node.work = *work;
        if (!error.empty()) {
            state.phase = TaskPhase::Failed;
            state.result = TaskResult{task.attempt, Outcome::WorkError, {}, error};
            return;
        }
        task.manifest = ready.manifest;
        task.probes = ready.probes;
        task.needs = state.reservation = ready.needs;
        node.inputs_bound = true;
    }

    static void require_unused_geometry(const TaskState& state) {
        if (state.spec.task.kind != TaskKind::Geometry || state.phase != TaskPhase::Pending ||
            state.spec.inputs_bound || state.attempts || state.spec.dependencies.empty())
            throw std::runtime_error("invalid journal geometry omission");
    }

    void replay_record(const JsonValue& record, JobTime now) {
        const auto& op = field(record, "op", Type::String).str;
        if (op == "add") {
            check_fields(record, {"op", "graph"});
            insert(make_job(read_graph(field(record, "graph", Type::Array))));
            return;
        }
        if (op == "finish") {
            check_fields(record, {"op", "result"});
            auto result = decode_result(field(record, "result", Type::String).str);
            if (result.manifest) throw std::runtime_error("manifest result does not belong in journal");
            auto& state = at(result.attempt.job, result.attempt.task);
            apply_result(state, std::move(result));
            return;
        }
        const auto& job = field(record, "job", Type::String).str;
        if (op == "cancel") {
            std::vector<Attempt> unsent;
            if (record.find("unsent")) {
                check_fields(record, {"op", "job", "unsent"});
                for (const auto& entry : field(record, "unsent", Type::Array).arr) {
                    check_fields(entry, {"task", "number"});
                    Attempt attempt{job, field(entry, "task", Type::String).str,
                                    count(field(entry, "number", Type::Number), kMaxAttempts)};
                    validate_attempt(attempt);
                    unsent.push_back(std::move(attempt));
                }
            } else check_fields(record, {"op", "job"});
            apply_cancel(job, unsent);
            return;
        }
        auto& state = at(job, field(record, "task", Type::String).str);
        if (op == "omit-geometry") {
            check_fields(record, {"op", "job", "task"});
            require_unused_geometry(state);
            state.phase = TaskPhase::Omitted;
        } else if (op == "bind") {
            std::optional<double> work;
            if (record.find("work")) {
                check_fields(record, {"op", "job", "task", "ready", "error", "work"});
                work = field(record, "work", Type::Number).num;
            } else check_fields(record, {"op", "job", "task", "ready", "error"});
            bind(state, decode_task(field(record, "ready", Type::String).str), field(record, "error", Type::String).str, work);
        } else if (op == "start") {
            check_fields(record, {"op", "job", "task", "number", "node", "gpu"});
            const auto& gpu = *record.find("gpu");
            std::optional<unsigned> device;
            if (!gpu.is_null()) device = count(field(record, "gpu", Type::Number), 65535);
            activate(state, count(field(record, "number", Type::Number), kMaxAttempts),
                     validate_node(field(record, "node", Type::String).str), device, now);
        } else {
            if (op == "resume" || op == "resume-partition") {
                check_fields(record, {"op", "job", "task", "disk", "ram", "vram"});
                recover_receipt(state);
                apply_resume(jobs.at(job), state, op == "resume-partition");
                state.reservation.disk_bytes = decimal(field(record, "disk", Type::String));
                state.reservation.ram_bytes = decimal(field(record, "ram", Type::String));
                state.reservation.vram_bytes = decimal(field(record, "vram", Type::String));
            } else if (op == "retire") {
                check_fields(record, {"op", "job", "task"});
                retire(state);
            } else throw std::runtime_error("unknown journal record");
        }
    }
    void replay(JobTime now) {
        if (!fs::exists(journal)) return;
        BufferedInputFile in(journal, std::ios::binary);
        if (!in) throw std::runtime_error("cannot read job journal");
        std::string line;
        std::uintmax_t committed = 0;
        bool discard_tail = false;
        for (;;) {
            line.clear();
            // A bounded line read; only a final unfinished append is recoverable.
            char byte;
            while (in.get(byte) && byte != '\n') {
                if (line.size() == kMaxJournalRecord) throw std::runtime_error("oversize job journal row");
                line += byte;
            }
            if (!in) {
                if (!in.eof() || in.bad()) throw std::runtime_error("cannot read job journal row");
                discard_tail = !line.empty();
                break;
            }
            replay_record(parse_record(line, kMaxJournalRecord), now);
            committed += line.size() + 1;
        }
        in.close();
        if (discard_tail) { fs::resize_file(journal, committed); sync_file(journal); }
        for (auto& entry : jobs) {
            for (auto& state : entry.second.tasks) recover_receipt(state);
            update_blocked(entry.second);
        }
    }

    Receipt authorization(std::string_view node, const TaskResult& result) {
        const auto* state = find(result.attempt.job, result.attempt.task);
        if (!state || !owns(*state, node, result.attempt)) return Receipt::Stale;
        if (state->result) return same(*state->result, result) ? Receipt::AlreadyPublished : Receipt::Stale;
        if (!live(state->phase) || (state->phase == TaskPhase::Stopping && result.outcome == Outcome::Completed))
            return Receipt::Stale;
        return Receipt::Published;
    }
};

JobScheduler::JobScheduler(fs::path profile, JobTime now) : impl_(std::make_unique<Impl>(std::move(profile), now)) {}
JobScheduler::~JobScheduler() = default;

void JobScheduler::add_job(std::vector<TaskNode> graph) {
    auto job = make_job(std::move(graph));
    const auto record = graph_record(job);
    const auto& id = job.tasks.front().spec.task.attempt.job;
    std::lock_guard<std::mutex> lock(impl_->mutex);
    if (impl_->jobs.count(id)) throw std::invalid_argument("duplicate job ID");
    impl_->append(record);
    impl_->insert(std::move(job));
}

bool JobScheduler::bind_inputs(const TaskSpec& task, const std::string& error, std::optional<double> work) {
    const auto& a = task.attempt;
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->check();
    auto& state = impl_->at(a.job, a.task);
    if (state.phase != TaskPhase::Pending || state.attempts || state.spec.inputs_bound ||
        state.spec.dependencies.empty() || state.spec.task.kind != task.kind || a.number != 1) return false;
    for (const auto& dep : state.spec.dependencies)
        if (!satisfied(impl_->at(a.job, dep).phase)) return false;
    if (work && !valid_work(task, *work)) throw std::invalid_argument("invalid bound task work");
    JsonWriter w(false);
    w.object().field("op", "bind").field("job", a.job).field("task", a.task)
        .field("ready", encode_task(task)).field("error", error);
    if (work) w.field_raw("work", json_number_exact(*work));
    impl_->append(w.end().str());
    Impl::bind(state, task, error, work);
    if (!error.empty()) update_blocked(impl_->jobs.at(a.job));
    return true;
}

void JobScheduler::omit_geometry(const Attempt& a) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->check();
    auto& state = impl_->at(a.job, a.task);
    if (state.phase != TaskPhase::Pending) return;
    for (const auto& dep : state.spec.dependencies)
        if (!satisfied(impl_->at(a.job, dep).phase)) throw std::logic_error("geometry inputs are incomplete");
    Impl::require_unused_geometry(state);
    impl_->simple("omit-geometry", a.job, a.task);
    state.phase = TaskPhase::Omitted;
}

std::map<std::string, std::vector<TaskNode>> JobScheduler::registered_jobs() const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->check();
    std::map<std::string, std::vector<TaskNode>> graph;
    for (const auto& [id, job] : impl_->jobs) {
        auto& tasks = graph[id];
        for (const auto& state : job.tasks) tasks.push_back(state.spec);
    }
    return graph;
}

std::vector<Assignment> JobScheduler::preview(const std::vector<TaskNode>& graph,
                                               const std::vector<NodeResources>& nodes) {
    auto slots = make_capacity(nodes);
    return preview_plan(make_job(graph), slots);
}

std::vector<Assignment> JobScheduler::preview(JobTime now, const std::vector<TaskNode>& graph,
                                               const std::vector<NodeResources>& nodes) const {
    auto slots = make_capacity(nodes);
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        impl_->check();
        for (const auto& entry : impl_->jobs) for (const auto& state : entry.second.tasks) {
            if (!live(state.phase) || state.deadline <= now) continue;
            const auto slot = std::find_if(slots.begin(), slots.end(),
                [&](const Capacity& n) { return n.info.id == state.node; });
            if (slot == slots.end()) continue;
            const double remaining = remaining_work(state, now);
            const bool unknown = remaining <= 0;
            const double finish = unknown ? std::chrono::duration<double>(state.deadline - now).count() : remaining;
            slot->charge({state.reservation, state.gpu, finish, state.estimated || unknown, unknown});
        }
    }
    return preview_plan(make_job(graph), slots);
}

std::vector<Assignment> JobScheduler::dispatch(JobTime now, const std::vector<NodeResources>& nodes,
                                               const Eligible& eligible) {
    auto capacity = make_capacity(nodes);
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->check();
    for (auto& [job_id, job] : impl_->jobs) {
        for (auto& state : job.tasks) {
            if (!live(state.phase)) continue;
            if (now >= state.deadline) {
                impl_->simple("retire", job_id, state.spec.task.attempt.task);
                Impl::retire(state);
                continue;
            }
            const double remaining = remaining_work(state, now);
            // Unknown and overdue work still owns its reservation, but cannot justify
            // deferring an offer to another node or GPU that can run immediately.
            for (auto& node : capacity)
                if (node.info.id == state.node)
                    node.charge({state.reservation, state.gpu, remaining, state.estimated, remaining <= 0});
        }
        update_blocked(job);
    }
    std::vector<Assignment> offers;
    for (auto& [job_id, job] : impl_->jobs) for (auto i : job.order) {
        auto& state = job.tasks[i];
        if (state.phase != TaskPhase::Pending || state.attempts >= kMaxAttempts ||
            std::any_of(state.spec.dependencies.begin(), state.spec.dependencies.end(), [&](const auto& dep) {
                return !satisfied(job.tasks[job.index.at(dep)].phase);
            })) continue;
        const auto& task = state.spec.task;
        auto choice = choose(capacity, state.spec, state.reservation, 0, eligible, state.excluded);
        if (!choice.slot && !state.excluded.empty())
            choice = choose(capacity, state.spec, state.reservation, 0, eligible);
        auto* best = choice.slot;
        const auto best_gpu = choice.gpu;
        if (!best || choice.ready > 0) continue;
        const auto number = state.attempts + 1;
        JsonWriter w(false);
        w.object().field("op", "start").field("job", job_id).field("task", task.attempt.task)
            .field("number", static_cast<int>(number)).key("gpu");
        if (best_gpu) w.value(static_cast<int>(*best_gpu)); else w.raw("null");
        const auto& node = best->info;
        impl_->append(w.field("node", node.id).end().str());
        Impl::activate(state, number, node.id, best_gpu, now);
        state.predicted_seconds = choice.finish;
        state.estimated = choice.estimated;
        // Even zero-pair shards reserve resources until they return a result.
        best->charge({state.reservation, best_gpu, choice.finish, choice.estimated, choice.finish <= 0});
        auto assigned = task;
        assigned.attempt.number = number;
        offers.push_back({std::move(assigned), node.id, best_gpu, state.checkpoint, choice.estimated,
                          choice.finish, choice.transfer, std::move(choice.refusals)});
    }
    return offers;
}

std::optional<Assignment> JobScheduler::active(std::string_view node, const Attempt& attempt) const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->check();
    const auto* state = impl_->find(attempt.job, attempt.task);
    if (!state || !live(state->phase) || !Impl::owns(*state, node, attempt)) return {};
    auto task = state->spec.task;
    task.attempt = attempt;
    return Assignment{std::move(task), state->node, state->gpu, state->checkpoint, false};
}

Reconnect JobScheduler::reconnect(std::string_view node, const Attempt& attempt, JobTime now) {
    validate_attempt(attempt);
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->check();
    auto* state = impl_->find(attempt.job, attempt.task);
    if (!state || !Impl::owns(*state, node, attempt)) return Reconnect::Stop;
    if (state->result && !live(state->phase)) return Reconnect::Finished;
    if (!live(state->phase)) return Reconnect::Stop;
    if (now >= state->deadline) {
        impl_->simple("retire", attempt.job, attempt.task);
        Impl::retire(*state);
        update_blocked(impl_->jobs.at(attempt.job));
        return Reconnect::Stop;
    }
    state->deadline = now + kAttemptTimeout;
    return state->phase == TaskPhase::Stopping ? Reconnect::Stop : Reconnect::Continue;
}

void JobScheduler::cancel(std::string_view job, const std::vector<Attempt>& unsent) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    const auto found = impl_->jobs.find(job);
    if (found == impl_->jobs.end()) throw std::invalid_argument("unknown job ID");
    JsonWriter w(false);
    w.object().field("op", "cancel").field("job", found->first);
    if (!unsent.empty()) {
        w.key("unsent").array();
        for (const auto& attempt : unsent) {
            if (!impl_->cancellable_unsent(job, attempt)) continue;
            w.object().field("task", attempt.task).field("number", static_cast<int>(attempt.number)).end();
        }
        w.end();
    }
    impl_->append(w.end().str());
    impl_->apply_cancel(found->first, unsent);
}

bool JobScheduler::resume(std::string_view job, std::string_view task, std::optional<Requirements> needs) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->check();
    auto* state = impl_->find(job, task);
    if (!state || !Impl::resumable(*state)) return false;
    const auto& a = state->spec.task.attempt;
    const auto& cost = needs ? *needs : state->spec.task.needs;
    const bool partition = Impl::partition_train(*state);
    impl_->append(JsonWriter(false).object().field("op", partition ? "resume-partition" : "resume")
        .field("job", a.job).field("task", a.task)
        .field("disk", std::to_string(cost.disk_bytes)).field("ram", std::to_string(cost.ram_bytes))
        .field("vram", std::to_string(cost.vram_bytes)).end().str());
    Impl::apply_resume(impl_->jobs.at(a.job), *state, partition);
    state->reservation = cost;
    return true;
}

std::optional<TaskStatus> JobScheduler::status(std::string_view job, std::string_view task) const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->check();
    const auto* state = impl_->find(job, task);
    if (!state) return std::nullopt;
    return TaskStatus{state->phase, state->attempts, state->node, state->result,
                      state->reservation, Impl::reactivatable(*state)};
}

fs::path JobScheduler::result_blob(const Blob& blob) const {
    validate_blob(blob);
    return impl_->blob_path(blob);
}

VerifiedResult JobScheduler::prepare_result(std::string_view node, const TaskResult& result,
                                             Store& store, const Fetch& fetch) {
    const auto receipt_bytes = encode_result(result).size();
    VerifiedResult verified(impl_->owner, validate_node(node), result);
    TaskKind kind{};
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        impl_->check();
        verified.verdict_ = impl_->authorization(node, result);
        if (verified.verdict_ != Receipt::Published) return verified;
        kind = impl_->at(result.attempt.job, result.attempt.task).spec.task.kind;
    }
    if (!result.manifest) {
        if (kind == TaskKind::Train && result.outcome == Outcome::Stopped)
            throw std::invalid_argument("stopped training requires a checkpoint manifest");
        return verified;
    }
    const auto& blob = *result.manifest;
    if (blob.size > kMaxManifestBytes) throw std::invalid_argument("result manifest exceeds size limit");
    auto manifest_pin = store.ensure_local(blob, fetch);
    const auto bytes = read_small(*manifest_pin, kMaxManifestBytes);
    Sha256 sha;
    sha.update(reinterpret_cast<const std::uint8_t*>(bytes.data()), bytes.size());
    if (bytes.size() != blob.size || sha.hex() != blob.sha256) throw std::runtime_error("result manifest hash mismatch");
    const auto files = decode_manifest(bytes);
    if (files.empty()) throw std::invalid_argument("empty result manifest");
    bool checkpoint = false, config = false;
    for (const auto& file : files) {
        if (file.role != FileRole::Result && file.role != FileRole::Checkpoint)
            throw std::invalid_argument("unexpected result manifest role");
        checkpoint |= file.role == FileRole::Checkpoint;
        config |= file.role == FileRole::Result && file.path == "config.json";
    }
    if (result.outcome == Outcome::Stopped && (!checkpoint || !config))
        throw std::invalid_argument("stopped result requires checkpoint and config.json");
    const auto promote = [&](const Blob& content, const PinnedFile& cached) {
        const auto path = result_blob(content);
        if (fs::exists(path)) {
            copy_verified(path, content, path);
            return;
        }
        const auto pin = cached ? cached : store.ensure_local(content, fetch);
        // Never hold this lock while fetching from a worker. A second publisher
        // can reuse the durable blob without reserving another copy.
        const std::lock_guard<std::mutex> lock(impl_->promotion);
        const auto staging = path.parent_path() / ".incoming";
        // Unpublished blobs also stay on disk, and charged, so a retry can reuse them.
        DiskReservation space;
        if (!fs::exists(path)) space = store.reserve_output(staging, content.size, path);
        copy_verified_at(*pin, content, path, staging);
    };
    promote(blob, manifest_pin);
    manifest_pin.reset();
    for (const auto& file : files) promote(file.blob, {});
    verified.receipt_space_ = store.reserve_output(impl_->root / "results", receipt_bytes, impl_->receipt(result.attempt));
    return verified;
}

Receipt JobScheduler::publish_result(VerifiedResult verified) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->check();
    if (verified.owner_ != impl_->owner || verified.verdict_ == Receipt::Stale) return Receipt::Stale;
    const auto& result = verified.result_;
    const auto verdict = impl_->authorization(verified.node_, result);
    if (verdict != Receipt::Published || verified.verdict_ != Receipt::Published)
        return verdict == Receipt::Published ? Receipt::Stale : verdict;
    const auto encoded = encode_result(result);
    if (result.manifest) {
        // This receipt is the only commit point. The referenced manifest and its blobs
        // are already durable, independent of transfer cache eviction and journal state.
        try {
            const auto path = impl_->receipt(result.attempt);
            fs::create_directories(path.parent_path());
            sync_directory(path.parent_path().parent_path());
            sync_directory(path.parent_path().parent_path().parent_path());
            sync_directory(impl_->root / "results");
            atomic_text(path, encoded);
        } catch (...) { impl_->failed = true; throw; }
    } else {
        impl_->append(JsonWriter(false).object().field("op", "finish").field("result", encoded).end().str());
    }
    auto& job = impl_->jobs.at(result.attempt.job);
    auto& state = impl_->at(result.attempt.job, result.attempt.task);
    Impl::apply_result(state, std::move(verified.result_));
    update_blocked(job);
    return Receipt::Published;
}

} // namespace spirula::cluster
