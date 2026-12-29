#include "app/cluster/Coordinator.h"
#include "app/cluster/Placement.h"
#include "app/cluster/Training.h"
#include "cluster/LocalControl.h"
#include "cluster/jobs/JobFiles.h"
#include "cluster/jobs/TaskFields.h"
#include "cluster/store/ManifestPaths.h"
#include "cluster/store/PathSafety.h"
#include "cluster/training/BenchmarkJobs.h"
#include "cluster/training/Capture.h"
#include "cluster/training/MeshJobs.h"
#include "cluster/training/Models.h"
#include "cluster/training/PartitionStages.h"
#include "core/AtomicFile.h"
#include "core/HashLedger.h"
#include "data/JsonWrite.h"

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <limits>
#include <mutex>
#include <set>
#include <tuple>
#include <unordered_set>

#ifdef __linux__
#include <linux/fs.h>
#include <sys/syscall.h>
#endif

namespace spirula::cluster {
namespace {
namespace fs = std::filesystem;
using namespace jobs_detail;
using Clock = std::chrono::steady_clock;
using Type = JsonValue::Type;
using Names = std::vector<std::string>;
using Key = std::tuple<std::string, std::string, unsigned>;
Key key(const Attempt& a) { return {a.job, a.task, a.number}; }
constexpr std::size_t table_limit = 64u << 20;
constexpr const char* phases[] = {"pending", "active", "stopping", "completed", "stopped", "failed", "cancelled", "blocked"};

bool selected(const Names& nodes, const std::string& name) {
    return nodes.empty() || std::find(nodes.begin(), nodes.end(), name) != nodes.end();
}

bool delivered_result(TaskPhase phase) {
    return phase == TaskPhase::Completed || phase == TaskPhase::Stopped;
}

bool live_attempt(TaskPhase phase) {
    return phase == TaskPhase::Active || phase == TaskPhase::Stopping;
}

struct QueuedOffer {
    Assignment assignment;
    bool returned = false;
};

struct Observation {
    Clock::time_point start = Clock::now();
    std::atomic<std::uint64_t> transferred{0};
    std::optional<unsigned> gpu;
    double seconds = 0;
};

double makespan(const std::vector<Assignment>& plan) {
    double finish = 0;
    for (const auto& task : plan) finish = std::max(finish, task.finish_seconds);
    return finish;
}

struct Forecast {
    std::unordered_set<std::uint64_t> resident;
    std::uint64_t bytes = 0;
};

struct Submission {
    PreparedJob spec;
    Names nodes;
    fs::path work;
    std::string gpu_model;
    std::map<std::string, std::vector<std::pair<std::uint64_t, std::uint64_t>>> sizes;
    std::map<std::string, std::shared_ptr<const Product>> products;
    std::set<std::string> waiting;
    bool binding = false;
    bool dataset_pending = false;
    fs::path dataset;
    BlobFiles aligned;

    fs::path metadata(const TaskSpec& task, const Blob& blob, const char* name) const {
        const auto it = spec.inputs.find(blob.sha256);
        if (it != spec.inputs.end()) return it->second;
        return work / ("ready-" + task.attempt.task) / name;
    }

    fs::path options(const TaskSpec& task) const {
        const auto bytes = read_small(metadata(task, task.manifest, "manifest"), table_limit);
        for (const auto& file : decode_manifest(bytes))
            if (file.path == "stage.json") return metadata(task, file.blob, "stage.json");
        throw std::invalid_argument("missing dataset stage configuration");
    }

    void write_split(JsonWriter& w) const {
        for (const auto& node : spec.graph) {
            if (node.task.kind != TaskKind::PartitionSplit) continue;
            w.field("split_parts", static_cast<int>(node.task.settings.find("parts")->as_int()))
                .field("experimental", true).field("merged_quality_may_be_lower", true);
            return;
        }
    }

    void index(const TaskNode& node) {
        if (!node.dependencies.empty() && !node.inputs_bound) waiting.insert(node.task.attempt.task);
        index_inputs(node.task);
    }

    const TaskNode& task(const Attempt& a) const {
        const auto it = std::find_if(spec.graph.begin(), spec.graph.end(),
            [&](const auto& node) { return node.task.attempt.task == a.task; });
        if (it == spec.graph.end()) throw std::invalid_argument("unknown task in submission");
        return *it;
    }

    void index_inputs(const TaskSpec& task) {
        const auto& sha = task.manifest.sha256;
        auto [it, fresh] = sizes.try_emplace(sha);
        if (!fresh) return;
        const auto files = decode_manifest(read_small(metadata(task, task.manifest, "manifest"), table_limit));
        std::set<std::string_view> seen;
        for (const auto& f : files) if (seen.insert(f.blob.sha256).second)
            it->second.emplace_back(cache_hint(f.blob.sha256), f.blob.size);
    }

    template<class F>
    void each_input(const TaskSpec& task, F visit) const {
        visit(cache_hint(task.manifest.sha256), task.manifest.size);
        if (task.probes) visit(cache_hint(task.probes->sha256), task.probes->size);
        for (const auto& [hint, size] : sizes.at(task.manifest.sha256)) visit(hint, size);
    }

    std::uint64_t remaining(const TaskSpec& task, const Inventory& info, const Forecast* forecast) const {
        std::uint64_t bytes = 0;
        each_input(task, [&](std::uint64_t hint, std::uint64_t size) {
            if ((!forecast || !forecast->resident.count(hint)) &&
                !std::binary_search(info.cached.begin(), info.cached.end(), hint)) bytes += size;
        });
        return bytes;
    }

    bool allows(const TaskSpec& task, const Inventory& m, std::optional<unsigned> gpu) const {
        if (task.kind == TaskKind::Benchmark) {
            const auto target = task.settings.find("target")->as_int();
            return nodes.at(static_cast<std::size_t>(target)) == m.resources.id &&
                (!gpu || *gpu == task.settings.find("device")->as_int());
        }
        return task.kind != TaskKind::Train || gpu_model.empty() ||
               (gpu && *gpu < m.gpu_names.size() && m.gpu_names[*gpu] == gpu_model);
    }

    void save_selection(const Names& names) const {
        JsonWriter w(false);
        w.object().field("output", spec.output.u8string()).field("gpu_model", gpu_model).key("nodes").array();
        for (const auto& name : names) w.value(name);
        atomic_text(work / "selection.json", w.end().end().str());
    }

    void save() const {
        AtomicOutputFile file(work / "sources");
        for (const auto& [sha, path] : spec.inputs)
            file.stream() << sha << ' ' << json_quote(path.u8string()) << '\n';
        file.close_checked();
        file.commit(FileSync::BeforePublish);
        save_selection(nodes);
    }

    void load() {
        const auto selection = parse_record(read_small(work / "selection.json", kMaxPayloadBytes), kMaxPayloadBytes);
        spec.output = fs::u8path(field(selection, "output", Type::String).str);
        if (selection.has("gpu_model")) gpu_model = field(selection, "gpu_model", Type::String).str;
        for (const auto& name : field(selection, "nodes", Type::Array).arr) nodes.push_back(name.as_string());
        BufferedInputFile file(work / "sources", std::ios::binary);
        std::string line;
        while (std::getline(file, line)) {
            if (line.size() < 68 || line[64] != ' ') throw std::runtime_error("invalid source index");
            const auto path = json_parse(line.substr(65));
            if (path.as_string().empty()) throw std::runtime_error("invalid source path");
            spec.inputs.emplace(line.substr(0, 64), fs::u8path(path.str));
        }
        if (file.bad() || !file.eof()) throw std::runtime_error("cannot read cluster sources");
    }
};

struct Temporary {
    fs::path path;
    ~Temporary() { if (!path.empty()) { std::error_code ec; fs::remove_all(path, ec); } }
};

fs::path destination(const Submission& job, const Attempt& a) {
    return job.spec.output / a.job / a.task / ("attempt-" + std::to_string(a.number));
}

void verify_delivery(const fs::path& output, Manifest files) {
    if (!fs::is_directory(detail::plain_status(output)))
        throw std::runtime_error("output is not a directory");
    const ManifestPaths expected(std::move(files));
    std::size_t matched = 0;
    for (const auto& entry : fs::recursive_directory_iterator(output)) {
        const auto& path = entry.path();
        const auto name = path.lexically_relative(output).generic_u8string();
        if (name.find('\\') != std::string::npos) throw std::runtime_error("unexpected output path: " + name);
        if (fs::is_directory(detail::plain_status(path))) {
            if (!expected.is_directory(name)) throw std::runtime_error("unexpected output directory: " + name);
        } else {
            const auto* file = expected.file(name);
            if (!file) throw std::runtime_error("unexpected output file: " + name);
            if (fs::file_size(path) != file->blob.size || sha256_file(path) != file->blob.sha256)
                throw std::runtime_error("output content differs from the acknowledged result: " + name);
            ++matched;
        }
    }
    if (matched != expected.files().size()) throw std::runtime_error("acknowledged output files are missing");
}

void install_delivery(const fs::path& stage, const fs::path& output) {
    // POSIX rename may replace an empty directory created while delivery was in flight.
#ifdef _WIN32
    if (MoveFileExW(stage.c_str(), output.c_str(), 0)) return;
    const std::error_code error(static_cast<int>(GetLastError()), std::system_category());
#elif defined(__linux__) && defined(SYS_renameat2)
    if (syscall(SYS_renameat2, AT_FDCWD, stage.c_str(), AT_FDCWD, output.c_str(), RENAME_NOREPLACE) == 0) return;
    const std::error_code error(errno, std::generic_category());
#elif defined(__APPLE__)
    if (renamex_np(stage.c_str(), output.c_str(), RENAME_EXCL) == 0) return;
    const std::error_code error(errno, std::generic_category());
#else
    const auto error = std::make_error_code(std::errc::operation_not_supported);
#endif
    throw fs::filesystem_error("cannot install cluster output", stage, output, error);
}

std::string new_id() {
    const auto now = std::chrono::system_clock::now().time_since_epoch();
    return std::to_string(std::chrono::duration_cast<std::chrono::milliseconds>(now).count()) + "-" + net::random_token().substr(0, 8);
}

void write_task(JsonWriter& w, const TaskSpec& task, const TaskStatus& s, const std::string& progress,
                const fs::path& output, const std::string& error = {}, const Assignment* plan = nullptr,
                const Observation* run = nullptr, const std::string* warning = nullptr,
                const PlacementError* placement = nullptr) {
    const auto& need = plan ? task.needs : s.reservation;
    w.object().field("id", task.attempt.task).field("node", s.node).field("phase", phases[static_cast<unsigned>(s.phase)])
        .field("attempt", static_cast<int>(s.attempts)).field("progress", progress)
        .field("detail", !error.empty() ? error : s.result ? s.result->detail : std::string())
        .field_raw("disk_bytes", std::to_string(need.disk_bytes)).field_raw("ram_bytes", std::to_string(need.ram_bytes))
        .field_raw("vram_bytes", std::to_string(need.vram_bytes)).field("cores", static_cast<int>(need.cores))
        .field("output", output.u8string()).field("kind", task_kind_name(task.kind));
    if (task.kind == TaskKind::Benchmark) w.field("capability", benchmark_capability(task));
    if (warning) w.field("speed_warning", *warning);
    const auto gpu = plan ? plan->gpu_index : run ? run->gpu : std::optional<unsigned>{};
    if (gpu) w.field("gpu", int(*gpu)); else w.field_raw("gpu", "null");
    if (plan) {
        w.field("estimated", plan->estimated).field("finish_seconds", plan->finish_seconds)
            .field_raw("node_disk_bytes", std::to_string(plan->node_disk_bytes))
            .field_raw("transfer_bytes", std::to_string(plan->transfer_bytes)).key("refusals").array();
        for (const auto& refusal : plan->refusals) w.value(placement_text(refusal));
        w.end();
        if (!plan->refusals.empty()) write_placement(w, {}, plan->refusals);
    } else if (run) {
        w.field("seconds", run->seconds > 0 ? run->seconds : std::chrono::duration<double>(Clock::now() - run->start).count())
            .field_raw("transferred_bytes", std::to_string(run->transferred.load()));
    }
    if (placement) write_placement(w, placement->task, placement->refusals, placement->mixed);
    w.end();
}

}  // namespace

struct Coordinator::Impl {
    fs::path root;
    Store& cache;
    JobScheduler scheduler;
    HashLedger hashes;
    std::string local;
    Rates rates;
    mutable std::mutex mutex;
    std::map<std::string, Machine> machines;
    std::map<std::string, std::uint64_t> clears;
    std::uint64_t clear_generation = 0;
    std::map<std::string, Submission> jobs;
    std::map<Key, QueuedOffer> offers;
    std::map<Key, std::shared_ptr<const BlobFiles>> sources;
    std::map<Key, std::string> publishing;
    std::map<Key, std::string> speed_warnings;
    std::map<Key, std::shared_ptr<Observation>> observed;

    Impl(fs::path storage, Store& store, std::string name, std::string revision)
        : root(std::move(storage)), cache(store), scheduler(root, Clock::now()), hashes(root / "input-hashes"),
          local(std::move(name)), rates(root / "speeds.json", std::move(revision)) {
        cache.drop_missing_results();  // Opening the scheduler removed interrupted copies.
        fs::create_directories(root / "submissions");
        if (fs::exists(root / "machines.json")) {
            const auto records = parse_record(read_small(root / "machines.json", kMaxPayloadBytes), kMaxPayloadBytes);
            for (const auto& record : field(records, "machines", Type::Array).arr) {
                const auto req = decode_control(record.as_string());
                auto& machine = machines[req.name];
                machine.limits = req.limits;
                machine.paused = req.action == Action::Pause;
            }
            if (records.has("clear_generation")) clear_generation = decimal(field(records, "clear_generation", Type::String));
            if (records.has("clears")) {
                for (const auto& [node, generation] : field(records, "clears", Type::Object).obj) {
                    const auto issued = decimal(generation);
                    clears.emplace(node, issued);
                    clear_generation = std::max(clear_generation, issued);
                }
            }
        }
        for (auto& [id, graph] : scheduler.registered_jobs()) {
            auto& job = jobs[id];
            job.work = root / "submissions" / id;
            job.spec.graph = std::move(graph);
            job.load();
            job.dataset_pending = fs::exists(job.work / "capture.inputs");
            for (const auto& spec : job.spec.graph) {
                const auto state = scheduler.status(id, spec.task.attempt.task);
                const Attempt current{id, spec.task.attempt.task, state->attempts};
                if (state->phase == TaskPhase::Omitted) continue;
                if (state->phase != TaskPhase::Completed && state->phase != TaskPhase::Cancelled &&
                    state->phase != TaskPhase::Failed && state->phase != TaskPhase::Blocked) job.index(spec);
                try {
                    if (state->result && state->result->manifest) deliver(job, *state->result, nullptr);
                } catch (const std::exception& e) {
                    publishing[key(current)] = "cannot recover acknowledged cluster output: " + std::string(e.what());
                }
            }
            std::unique_lock<std::mutex> lock(mutex);
            advance(job, lock);
        }
    }

    void advance(Submission& job, std::unique_lock<std::mutex>& lock) {
        if (job.binding || (job.waiting.empty() && !job.dataset_pending)) return;
        job.binding = true;
        struct Clear {
            bool& flag;
            ~Clear() { flag = false; }
        } clear{job.binding};
        for (;;) {
            TaskNode* next = nullptr;
            std::vector<TaskResult> receipts;
            if (job.dataset_pending) {
                bool complete = true;
                for (const auto& node : job.spec.graph) {
                    if (node.task.kind == TaskKind::Train || node.task.kind == TaskKind::PartitionSplit) break;
                    const auto& a = node.task.attempt;
                    const auto s = scheduler.status(a.job, a.task);
                    if (s->phase == TaskPhase::Omitted) continue;
                    if (s->phase != TaskPhase::Completed || publishing.count(key(s->result->attempt))) {
                        complete = false;
                        break;
                    }
                    receipts.push_back(*s->result);
                }
                if (complete) {
                    const auto& a = receipts.back().attempt;
                    publishing[key(a)] = {};
                    lock.unlock();
                    std::string error;
                    const auto dataset = job.spec.output / a.job / "dataset";
                    BlobFiles aligned;
                    try {
                        publish_dataset(job.spec, job.work, receipts, scheduler, cache);
                        if (fs::exists(job.work / "align-workspace")) {
                            auto files = decode_manifest(read_small(job.work / "aligned.inputs", table_limit));
                            for (const auto& file : files)
                                aligned.emplace(file.blob.sha256, resolve_path(dataset, file.path));
                            job.products["map"] = std::make_shared<Product>(
                                read_product(TaskKind::Map, dataset, std::move(files)));
                        }
                    } catch (const std::exception& e) { error = e.what(); }
                    lock.lock();
                    job.dataset_pending = false;
                    if (!error.empty()) {
                        publishing[key(a)] = error;
                        for (const auto& spec : job.spec.graph)
                            if ((spec.task.kind == TaskKind::Train || spec.task.kind == TaskKind::PartitionSplit) &&
                                job.waiting.erase(spec.task.attempt.task)) scheduler.bind_inputs(spec.task, error);
                        job.products.clear();
                        return;
                    }
                    job.dataset = dataset;
                    job.aligned = std::move(aligned);
                    publishing.erase(key(a));
                }
            }
            for (auto& spec : job.spec.graph) {
                const auto& a = spec.task.attempt;
                if (!job.waiting.count(a.task)) continue;
                if (scheduler.status(a.job, a.task)->phase != TaskPhase::Pending) {
                    job.waiting.erase(a.task);
                    continue;
                }
                receipts.clear();
                for (const auto& dep : spec.dependencies) {
                    const auto s = scheduler.status(a.job, dep);
                    if (s->phase == TaskPhase::Omitted) continue;
                    if (s->phase != TaskPhase::Completed || publishing.count(key(s->result->attempt))) {
                        receipts.clear();
                        break;
                    }
                    receipts.push_back(*s->result);
                }
                if (!receipts.empty()) { next = &spec; break; }
            }
            if (!next) break;
            std::optional<TaskSpec> ready;
            double work = next->work;
            std::string error;
            lock.unlock();
            try {
                std::vector<std::shared_ptr<const Product>> inputs;
                for (const auto& r : receipts) {
                    auto& product = job.products[r.attempt.task];
                    if (!product) {
                        auto files = decode_manifest(read_small(scheduler.result_blob(*r.manifest), table_limit));
                        const auto& source = job.task(r.attempt).task;
                        const auto directory = destination(job, r.attempt);
                        if (source.kind == TaskKind::Train) files = part_model(source, directory, files);
                        product = std::make_shared<Product>(read_product(source.kind, directory, std::move(files)));
                    }
                    inputs.push_back(product);
                }
                ready = bind_capture(next->task, job.spec.inputs, job.work, inputs, &work);
            } catch (const std::exception& e) { error = e.what(); }
            lock.lock();
            job.waiting.erase(next->task.attempt.task);
            if (!ready) {
                if (error.empty()) scheduler.omit_geometry(next->task.attempt);
                else scheduler.bind_inputs(next->task, error);
                continue;
            }
            if (!scheduler.bind_inputs(*ready, {}, work)) continue;
            next->task.manifest = std::move(ready->manifest);
            next->task.probes = std::move(ready->probes);
            next->task.needs = ready->needs;
            next->work = work;
            next->inputs_bound = true;
            job.index_inputs(next->task);
        }
        if (job.waiting.empty()) job.products.clear();
    }

    void save_machines() const {
        JsonWriter w(false);
        w.object().key("machines").array();
        for (const auto& [name, machine] : machines) {
            Request req{};
            req.action = machine.paused ? Action::Pause : Action::Resume;
            req.name = name;
            req.limits = machine.limits;
            w.value(encode_control(req));
        }
        w.end();
        if (clear_generation) w.field("clear_generation", std::to_string(clear_generation));
        if (!clears.empty()) {
            w.key("clears").object();
            for (const auto& [name, generation] : clears) w.field(name.c_str(), std::to_string(generation));
            w.end();
        }
        atomic_text(root / "machines.json", w.end().str());
    }

    std::vector<NodeResources> available(const Names& names, const Submission* draft = nullptr,
                                         std::map<std::string, Forecast>* forecasts = nullptr) const {
        std::vector<NodeResources> nodes;
        for (const auto& [name, m] : machines) {
            if (!m.online || m.paused || m.info.paused || !selected(names, name)) continue;
            auto n = m.info.resources;
            if (m.limits.disk_bytes) n.disk_bytes = std::min(n.disk_bytes, *m.limits.disk_bytes);
            if (m.limits.ram_bytes) n.ram_bytes = std::min(n.ram_bytes, *m.limits.ram_bytes);
            if (m.limits.cores) n.cores = std::min(n.cores, *m.limits.cores);
            if (m.limits.gpus) {
                const auto& gpus = *m.limits.gpus;
                for (unsigned i = 0; i < n.gpu_vram.size(); ++i)
                    if (std::find(gpus.begin(), gpus.end(), i) == gpus.end()) n.gpu_vram[i] = 0;
            }
            const auto* info = &m.info;
            n.bytes_per_second = rates.speed(*info, "network", {});
            n.speed = [this, info](const TaskSpec& task, std::optional<unsigned> gpu) {
                const auto capability = rate_capability(task);
                return capability.empty() ? 0.0 : rates.speed(*info, capability, gpu);
            };
            n.allows = [this, info, draft](const TaskSpec& task, std::optional<unsigned> gpu) {
                const auto& job = draft ? *draft : jobs.at(task.attempt.job);
                return (draft || !job.waiting.count(task.attempt.task)) && job.allows(task, *info, gpu);
            };
            auto* forecast = forecasts && name != local ? &(*forecasts)[name] : nullptr;
            n.transfer_bytes = [this, info, draft, forecast](const TaskSpec& task) -> std::uint64_t {
                if (info->resources.id == local) return 0;
                const auto& job = draft ? *draft : jobs.at(task.attempt.job);
                return job.remaining(task, *info, forecast);
            };
            if (forecast) n.planned = [info, draft, forecast, disk = n.disk_bytes](const TaskSpec& task) {
                const auto missing = draft->remaining(task, *info, forecast);
                const auto left = disk - forecast->bytes;
                if (task.needs.disk_bytes > left || missing > left - task.needs.disk_bytes) return;
                forecast->bytes += missing;
                draft->each_input(task, [&](std::uint64_t hint, std::uint64_t) { forecast->resident.insert(hint); });
            };
            nodes.push_back(std::move(n));
        }
        return nodes;
    }

    Commands update(const std::string& name, const Inventory& info) {
        if (info.resources.id != name) throw std::invalid_argument("worker changed its name");
        std::lock_guard<std::mutex> lock(mutex);
        auto& machine = machines[name];
        machine.info = info;
        if (!std::is_sorted(info.cached.begin(), info.cached.end()))
            std::sort(machine.info.cached.begin(), machine.info.cached.end());
        machine.online = true;
        Commands reply;
        reply.paused = machine.paused;
        reply.limits = machine.limits;
        if (const auto it = clears.find(name); it != clears.end()) reply.clear_cache = it->second;
        const auto now = Clock::now();
        for (const auto& active : info.active) {
            const auto it = offers.find(key(active.attempt));
            if (it != offers.end() && it->second.assignment.node == name) offers.erase(it);
            if (scheduler.reconnect(name, active.attempt, now) == Reconnect::Stop) reply.stop.push_back(active.attempt);
        }
        auto assigned = scheduler.dispatch(now, available({}), [&](const std::string& job, const std::string& node) {
            return selected(jobs.at(job).nodes, node);
        });
        for (auto& a : assigned) {
            const auto id = key(a.task.attempt);
            if (a.task.attempt.number > 1) {
                auto old = id;
                --std::get<2>(old);
                sources.erase(old);
                publishing.erase(old);
            }
            auto observation = std::make_shared<Observation>();
            observation->gpu = a.gpu_index;
            observed[id] = std::move(observation);
            offers.emplace(id, QueuedOffer{std::move(a)});
        }
        for (auto it = offers.begin(); it != offers.end();) {
            auto& offer = it->second;
            const auto& a = offer.assignment.task.attempt;
            const auto state = scheduler.status(a.job, a.task);
            if (!live_attempt(state->phase) || state->attempts != a.number) {
                it = offers.erase(it);
                continue;
            }
            if (state->phase == TaskPhase::Active && offer.assignment.node == name) {
                reply.offers.push_back(offer.assignment);
                offer.returned = true;
            }
            ++it;
        }
        return reply;
    }

    void cancel(const std::string& id) {
        std::vector<Attempt> unsent;
        const auto first = offers.lower_bound(Key{id, {}, 0});
        for (auto it = first; it != offers.end() && std::get<0>(it->first) == id; ++it) {
            if (it->second.returned) continue;
            const auto& a = it->second.assignment.task.attempt;
            const auto state = scheduler.status(id, a.task);
            if (state->phase == TaskPhase::Active && state->attempts == a.number) unsent.push_back(a);
        }
        scheduler.cancel(id, unsent);
        for (auto it = first; it != offers.end() && std::get<0>(it->first) == id;) {
            // Returned offers can still need the original limits and inputs during cleanup.
            if (it->second.returned) ++it;
            else it = offers.erase(it);
        }
    }

    Fetch source(const std::string& name, const Attempt& attempt) {
        const auto offer = scheduler.active(name, attempt);
        if (!offer) throw std::invalid_argument("input request for inactive attempt");
        const auto id = key(attempt);
        std::shared_ptr<const BlobFiles> files;
        std::shared_ptr<Observation> observation;
        const Submission* job = nullptr;
        {
            std::lock_guard<std::mutex> lock(mutex);
            if (const auto it = observed.find(id); it != observed.end()) observation = it->second;
            if (const auto it = sources.find(id); it != sources.end()) files = it->second;
            else job = &jobs.at(attempt.job);
        }
        if (!files) {
            auto allowed = std::make_shared<BlobFiles>();
            const auto& task = offer->task;
            const auto add_table = [&](const Blob& table, bool result) {
                const auto path = result ? scheduler.result_blob(table) : job->metadata(task, table, "manifest");
                allowed->emplace(table.sha256, path);
                for (const auto& file : decode_manifest(read_small(path, table_limit))) {
                    const auto& blob = file.blob;
                    auto original = job->spec.inputs.find(blob.sha256);
                    if (!result && original != job->spec.inputs.end()) allowed->emplace(blob.sha256, original->second);
                    else if (!result && file.path == "stage.json")
                        allowed->emplace(blob.sha256, job->metadata(task, blob, "stage.json"));
                    else if (!result && task.probes && job->aligned.count(blob.sha256))
                        allowed->emplace(blob.sha256, job->aligned.at(blob.sha256));
                    else allowed->emplace(blob.sha256, scheduler.result_blob(blob));
                }
            };
            add_table(task.manifest, false);
            if (task.probes) allowed->emplace(task.probes->sha256, job->metadata(task, *task.probes, "probes"));
            if (offer->checkpoint) add_table(*offer->checkpoint, true);
            std::lock_guard<std::mutex> lock(mutex);
            files = sources.emplace(id, std::move(allowed)).first->second;
        }
        const bool probe = offer->task.kind == TaskKind::Benchmark && benchmark_capability(offer->task) == "network";
        return [files, observation, probe, fetch = file_fetch(*files)](const Blob& b, std::uint64_t at, void* dst, std::size_t n) {
            if (probe && b.sha256 == network_sample().sha256 && b.size == kChunkBytes && !at && n == b.size)
                std::memset(dst, 0, n);
            else n = fetch(b, at, dst, n);
            if (observation) observation->transferred += n;
            return n;
        };
    }

    Receipt deliver(const Submission& job, const TaskResult& result, VerifiedResult* pending, double* rate = nullptr) {
        const auto& a = result.attempt;
        const auto requested = destination(job, a);
        fs::create_directories(job.spec.output);
        const auto output = resolve_path(job.spec.output, requested.lexically_relative(job.spec.output).generic_u8string());
        const bool exists = fs::exists(output);
        if (exists && pending) throw std::runtime_error("cluster output directory already exists");

        const auto& table = *result.manifest;
        const auto encoded = read_small(scheduler.result_blob(table), table_limit);
        Sha256 digest;
        digest.update(reinterpret_cast<const std::uint8_t*>(encoded.data()), encoded.size());
        if (encoded.size() != table.size || digest.hex() != table.sha256)
            throw std::runtime_error("acknowledged result manifest hash or size mismatch");
        auto manifest = decode_manifest(encoded);
        if (exists) {
            verify_delivery(output, std::move(manifest));
            return Receipt::Published;
        }

        fs::create_directories(output.parent_path());
        std::uint64_t bytes = 0;
        for (const auto& entry : manifest) {
            if (entry.blob.size > std::numeric_limits<std::uint64_t>::max() - bytes)
                throw DiskCapacityError("cluster result size exceeds the disk budget range");
            bytes += entry.blob.size;
        }
        const auto space = cache.reserve_output(output.parent_path(), bytes);
        // ponytail: Leave crash leftovers alone; the receipt can be delivered using a fresh stage.
        Temporary staging{reserve_file_directory(output)};
        for (const auto& entry : manifest) {
            copy_verified(scheduler.result_blob(entry.blob), entry.blob, resolve_path(staging.path, entry.path));
            cache.written(space, entry.blob.size);
        }
        HashLedger checked(job.work / ("verified-" + a.task + "-" + std::to_string(a.number)));
        const auto& task = job.task(a).task;
        Manifest actual;
        if (task.kind == TaskKind::Benchmark) {
            if (manifest.size() != 1 || manifest.front().path != "measurement.json")
                throw std::invalid_argument("invalid benchmark output");
            const auto speed = measured_rate(staging.path, benchmark_capability(task));
            if (rate) *rate = speed;
            actual = build_manifest(staging.path, checked);
            for (auto& entry : actual) entry.role = FileRole::Result;
        } else if (task.kind == TaskKind::Train) actual = training_outputs(staging.path, result.outcome, checked, true);
        else if (task.kind == TaskKind::Evaluate) actual = evaluation_outputs(staging.path, checked, true);
        else if (task.kind == TaskKind::PartitionSplit || task.kind == TaskKind::PartitionMerge)
            actual = partition_outputs(task, staging.path, checked, true);
        else if (task.kind == TaskKind::Mesh) actual = mesh_outputs(task, staging.path, checked);
        else actual = capture_outputs(task, stage_options(job.options(task)), staging.path, checked);
        if (actual.size() != manifest.size()) throw std::invalid_argument("incomplete task result");
        for (std::size_t i = 0; i < actual.size(); ++i) {
            const auto& x = actual[i];
            const auto& y = manifest[i];
            if (x.path != y.path || x.role != y.role || x.blob.sha256 != y.blob.sha256 || x.blob.size != y.blob.size)
                throw std::invalid_argument("task output differs from returned manifest");
        }
        if (pending) {
            const auto verdict = scheduler.publish_result(std::move(*pending));
            if (verdict != Receipt::Published) return verdict;
        }
        install_delivery(staging.path, output);
        staging.path.clear();
        return Receipt::Published;
    }

    Receipt publish(const std::string& name, const TaskResult& result, const Fetch& fetch) {
        const auto& a = result.attempt;
        const auto id = key(a);
        Receipt verdict;
        double rate = 0;
        bool delivering = false;
        try {
            auto verified = scheduler.prepare_result(name, result, cache, fetch);
            if (verified.verdict() != Receipt::Published) return verified.verdict();
            const Submission* job;
            {
                std::lock_guard<std::mutex> lock(mutex);
                job = &jobs.at(a.job);
                publishing[id] = {};
                delivering = true;
            }
            verdict = result.manifest ? deliver(*job, result, &verified, &rate) : scheduler.publish_result(std::move(verified));
        } catch (const DiskCapacityError& e) {
            // A reconnect would resend the same result while the worker retains
            // its workspace. Close this attempt with an actionable failure instead.
            const TaskResult failure{a, Outcome::WorkError, {}, e.what()};
            scheduler.publish_result(scheduler.prepare_result(name, failure, cache, {}));
            verdict = Receipt::Stale;
        } catch (const std::exception& e) {
            std::lock_guard<std::mutex> lock(mutex);
            const auto state = scheduler.status(a.job, a.task);
            if (state && state->attempts == a.number &&
                (live_attempt(state->phase) || (delivering && delivered_result(state->phase))))
                publishing[id] = e.what();
            throw;
        }
        std::unique_lock<std::mutex> lock(mutex);
        publishing.erase(id);
        sources.erase(id);
        offers.erase(id);
        const auto found = observed.find(id);
        auto* run = found == observed.end() ? nullptr : found->second.get();
        if (run) run->seconds = std::chrono::duration<double>(Clock::now() - run->start).count();
        if (verdict == Receipt::Published && result.outcome == Outcome::Completed && machines.count(name)) {
            const auto& spec = jobs.at(a.job).task(a);
            const auto& info = machines.at(name).info;
            try {
                if (spec.task.kind == TaskKind::Benchmark) {
                    std::optional<unsigned> device;
                    if (const auto* gpu = spec.task.settings.find("device")) device = gpu->as_int();
                    rates.record(info, benchmark_capability(spec.task), device, rate);
                } else if (run && run->seconds > 0 && spec.work > 0) {
                    const auto capability = rate_capability(spec.task);
                    if (!capability.empty())
                        rates.record(info, std::string(capability), run->gpu, spec.work / run->seconds);
                }
            } catch (const std::exception& e) { speed_warnings[id] = e.what(); }
        }
        if (verdict == Receipt::Published) advance(jobs.at(a.job), lock);
        return verdict;
    }

    JsonValue status(const std::string& id, const Submission& job) const {
        JsonWriter w(false);
        w.object().field("job", id).field("output", job.spec.output.u8string());
        job.write_split(w);
        if (!job.dataset.empty()) w.field("dataset", job.dataset.u8string());
        w.key("tasks").array();
        for (const auto& spec : job.spec.graph) {
            auto s = *scheduler.status(id, spec.task.attempt.task);
            if (s.phase == TaskPhase::Omitted) continue;
            const Attempt a{id, spec.task.attempt.task, s.attempts};
            const auto current = key(a);
            std::string progress, error;
            fs::path output;
            if (const auto found = machines.find(s.node); found != machines.end())
                for (const auto& live : found->second.info.active)
                    if (key(live.attempt) == current) progress = live.progress;
            const auto run = observed.find(current);
            const auto warning = speed_warnings.find(current);
            const auto emit = [&](const PlacementError* placement = nullptr) {
                write_task(w, spec.task, s, progress, output, error, nullptr,
                           run == observed.end() ? nullptr : run->second.get(),
                           warning == speed_warnings.end() ? nullptr : &warning->second, placement);
            };
            const auto transfer = publishing.find(current);
            if (delivered_result(s.phase)) {
                if (transfer == publishing.end()) output = destination(job, a);
                else {
                    error = transfer->second;
                    s.phase = error.empty() ? TaskPhase::Active : TaskPhase::Failed;
                }
            } else if (live_attempt(s.phase)) {
                if (transfer != publishing.end()) error = transfer->second;
            } else if (s.phase == TaskPhase::Pending &&
                       (spec.dependencies.empty() || (spec.inputs_bound && !job.waiting.count(a.task))) &&
                       std::all_of(spec.dependencies.begin(), spec.dependencies.end(), [&](const auto& dep) {
                           const auto phase = scheduler.status(id, dep)->phase;
                           return phase == TaskPhase::Completed || phase == TaskPhase::Omitted;
                       })) {
                // Use total capacity: reservations can delay a feasible task, not refuse it.
                try {
                    std::vector<TaskNode> ready;
                    ready.push_back({spec.task, {}, spec.work, spec.inputs_bound});
                    ready.front().task.needs = s.reservation;
                    JobScheduler::preview(ready, available(job.nodes));
                } catch (const PlacementError& e) {
                    error = e.what();
                    emit(&e);
                    continue;
                } catch (const std::runtime_error& e) { error = e.what(); }
            }
            emit();
        }
        return json_parse(w.end().end().str());
    }

    JsonValue models(const std::string& name) {
        std::vector<std::uint64_t> cached;
        {
            std::lock_guard<std::mutex> lock(mutex);
            const auto it = machines.find(name);
            if (it == machines.end()) throw std::invalid_argument("unknown machine: " + name);
            cached = it->second.info.cached;
        }
        JsonWriter w(false);
        w.object().field("name", name).key("models").array();
        for (const auto& file : installed_models()) {
            const auto sha = hashes.get(file.path);
            if (sha.empty()) throw std::runtime_error("cannot hash " + file.relative);
            w.object().field("id", file.id).field("file", file.relative).field("chosen", file.chosen)
                .field_raw("bytes", std::to_string(fs::file_size(file.path))).field("sha256", sha)
                .field("cached", std::binary_search(cached.begin(), cached.end(), cache_hint(sha))).end();
        }
        hashes.save();
        return json_parse(w.end().end().str());
    }

    std::vector<Assignment> plan(Submission& job, const Names& names, bool mixed) const {
        const auto now = Clock::now();
        std::map<std::string, Forecast> forecasts;
        const auto nodes = available(names, &job, &forecasts);
        job.gpu_model.clear();
        const auto& graph = job.spec.graph;
        if (mixed || (!graph.empty() && graph.back().task.kind == TaskKind::Evaluate) ||
            std::count_if(graph.begin(), graph.end(),
                [](const auto& s) { return s.task.kind == TaskKind::Train; }) < 2)
            return scheduler.preview(now, graph, nodes);

        std::set<std::string> models;
        for (const auto& node : nodes) {
            const auto& gpus = machines.at(node.id).info.gpu_names;
            for (unsigned g = 0; g < gpus.size(); ++g) if (node.gpu_vram[g]) models.insert(gpus[g]);
        }
        std::vector<Assignment> best;
        std::string chosen;
        std::optional<PlacementError> failure;
        for (const auto& model : models) {
            job.gpu_model = model;
            for (auto& [name, forecast] : forecasts) forecast = {};
            try {
                auto candidate = scheduler.preview(now, graph, nodes);
                if (best.empty() || makespan(candidate) < makespan(best)) {
                    best = std::move(candidate);
                    chosen = model;
                }
            } catch (const PlacementError& e) { failure = e; }
        }
        if (best.empty()) {
            if (!failure) return scheduler.preview(now, graph, nodes);
            throw PlacementError(std::move(failure->task), std::move(failure->refusals), true);
        }
        job.gpu_model = std::move(chosen);
        return best;
    }

    JsonValue submit(const Request& request) {
        const auto id = new_id();
        const auto work = root / "submissions" / id;
        if (!fs::create_directory(work)) throw std::runtime_error("job ID collision");
        Temporary temp{work};
        Submission job{{}, request.nodes, work};
        if (request.action == Action::Benchmark) {
            if (request.all && !job.nodes.empty()) throw std::invalid_argument("select machines or all, not both");
            if (!request.all && job.nodes.empty()) job.nodes.push_back(local);
            std::vector<NodeResources> targets;
            {
                std::lock_guard<std::mutex> lock(mutex);
                targets = available(job.nodes);
                for (const auto& name : job.nodes)
                    if (std::none_of(targets.begin(), targets.end(), [&](const auto& n) { return n.id == name; }))
                        throw std::invalid_argument(name + ": unknown, offline or paused");
                job.nodes.clear();
                for (const auto& node : targets) job.nodes.push_back(node.id);
            }
            job.spec = prepare_benchmarks(request.benchmarks, targets, id, work, hashes);
        } else job.spec = prepare_training(request.job_file, id, work, hashes);
        job.dataset_pending = fs::exists(work / "capture.inputs");
        for (const auto& spec : job.spec.graph) job.index(spec);
        std::lock_guard<std::mutex> lock(mutex);
        for (const auto& name : job.nodes) if (!machines.count(name)) throw std::invalid_argument("unknown machine: " + name);
        auto preview = plan(job, job.nodes, request.mixed_gpus);
        if (request.action == Action::Preview) {
            const auto finish = makespan(preview);
            const auto selected_model = job.gpu_model;
            const bool estimated = std::any_of(preview.begin(), preview.end(), [](const auto& p) { return p.estimated; });
            JsonWriter w(false);
            w.object().field("job", id).field("output", job.spec.output.u8string()).field("gpu_model", selected_model)
                .field("finish_seconds", finish).field("estimated", estimated);
            job.write_split(w);
            try {
                const double alone = makespan(plan(job, {local}, request.mixed_gpus));
                w.field("local_seconds", alone).field("slower", finish > alone);
            } catch (const PlacementError& e) {
                w.field_raw("local_seconds", "null").field("local_refusal", e.what()).field("slower", false)
                    .key("local").object();
                write_placement(w, e.task, e.refusals, e.mixed);
                w.end();
            } catch (const std::runtime_error& e) {
                w.field_raw("local_seconds", "null").field("local_refusal", e.what()).field("slower", false);
            }
            w.key("tasks").array();
            for (auto& a : preview) {
                for (const auto& [name, m] : machines) {
                    if (selected(job.nodes, name) && (!m.online || m.paused || m.info.paused))
                        a.refusals.push_back({name, m.online ? PlacementReason::Paused : PlacementReason::Offline});
                }
                write_task(w, a.task, {TaskPhase::Pending, 0, a.node, {}}, {}, {}, {}, &a);
            }
            return json_parse(w.end().end().str());
        }
        job.save();
        temp.path.clear();  // The journal may have committed even if the final sync fails.
        scheduler.add_job(job.spec.graph);
        auto it = jobs.emplace(id, std::move(job)).first;
        return status(id, it->second);
    }
};

Coordinator::Coordinator(fs::path storage, Store& cache, std::string local, std::string revision)
    : impl_(std::make_unique<Impl>(std::move(storage), cache, std::move(local), std::move(revision))) {}
Coordinator::~Coordinator() = default;

HostHooks Coordinator::hooks(const std::string& name) {
    return {[this, name](const Inventory& i) { return impl_->update(name, i); },
            [this, name](const Attempt& a) { return impl_->source(name, a); },
            [this, name](const TaskResult& r, const Fetch& fetch) { return impl_->publish(name, r, fetch); }};
}

void Coordinator::disconnected(const std::string& name) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    const auto it = impl_->machines.find(name);
    if (it != impl_->machines.end()) it->second.online = false;
}

void Coordinator::remove(const std::string& name) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->machines.erase(name);
    impl_->clears.erase(name);
    impl_->rates.forget(name);
    impl_->save_machines();
}

std::map<std::string, Machine> Coordinator::machines() const {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    auto results = impl_->machines;
    for (auto& [name, m] : results) m.rates = impl_->rates.results(name);
    return results;
}

void Coordinator::control(const std::string& name, const Request& request) {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    auto& m = impl_->machines.at(name);
    if (request.action == Action::Cache) {
        if (request.clear_cache) {
            if (impl_->clear_generation == std::numeric_limits<std::uint64_t>::max())
                throw std::overflow_error("cache clear request limit reached");
            auto& generation = impl_->clears[name];
            const auto previous = generation;
            generation = ++impl_->clear_generation;
            try { impl_->save_machines(); }
            catch (...) {
                --impl_->clear_generation;
                if (previous) generation = previous;
                else impl_->clears.erase(name);
                throw;
            }
        }
        return;
    }
    if (request.action == Action::Limits) {
        const auto next = request.limits.disk_bytes.value_or(UINT64_MAX);
        if (next < m.limits.disk_bytes.value_or(UINT64_MAX) &&
            (!m.info.active.empty() || std::any_of(impl_->offers.begin(), impl_->offers.end(),
                [&](const auto& offer) { return offer.second.assignment.node == name; })))
            throw std::invalid_argument("cannot lower the disk limit while this machine has assigned work");
        m.limits = request.limits;
    } else m.paused = request.action == Action::Pause;
    impl_->save_machines();
}

JsonValue Coordinator::job(const Request& r) {
    if (r.action == Action::Run || r.action == Action::Preview || r.action == Action::Benchmark) return impl_->submit(r);
    if (r.action == Action::Models) return impl_->models(r.name.empty() ? impl_->local : r.name);
    std::lock_guard<std::mutex> lock(impl_->mutex);
    auto& jobs = impl_->jobs;
    if (r.job_id.empty() && r.action == Action::Status && jobs.empty()) return impl_->status("", {});
    const auto found = r.job_id.empty() && !jobs.empty() ? std::prev(jobs.end()) : jobs.find(r.job_id);
    if (found == jobs.end()) throw std::invalid_argument("unknown job");
    auto& [id, job] = *found;
    if (r.action == Action::Cancel) impl_->cancel(id);
    if (r.action == Action::Resume) {
        const auto& names = r.nodes.empty() ? job.nodes : r.nodes;
        for (const auto& name : names) if (!impl_->machines.count(name)) throw std::invalid_argument("unknown machine: " + name);
        std::set<std::string_view> unfinishable_parts;
        for (const auto& spec : job.spec.graph) {
            if (spec.task.kind != TaskKind::PartitionMerge) continue;
            const auto merge = impl_->scheduler.status(id, spec.task.attempt.task);
            const bool unfinishable = merge->phase == TaskPhase::Failed ||
                (merge->phase == TaskPhase::Cancelled && !merge->reactivatable) ||
                std::any_of(spec.dependencies.begin(), spec.dependencies.end(), [&](const auto& dep) {
                    const auto s = impl_->scheduler.status(id, dep);
                    return s->phase != TaskPhase::Completed && s->phase != TaskPhase::Omitted &&
                           s->phase != TaskPhase::Pending && s->phase != TaskPhase::Active && !s->reactivatable &&
                           !(s->phase == TaskPhase::Stopped && s->attempts < kMaxAttempts);
                });
            if (unfinishable) unfinishable_parts.insert(spec.dependencies.begin(), spec.dependencies.end());
        }
        std::vector<TaskNode> stopped;
        bool exhausted = false, incomplete_split = false;
        for (const auto& spec : job.spec.graph) {
            const auto& task = spec.task;
            const auto state = impl_->scheduler.status(id, task.attempt.task);
            if (task.kind != TaskKind::Train || state->phase != TaskPhase::Stopped) continue;
            if (state->attempts >= kMaxAttempts) { exhausted = true; continue; }
            if (unfinishable_parts.count(task.attempt.task)) { incomplete_split = true; continue; }
            const auto previous = decode_manifest(read_small(impl_->scheduler.result_blob(*state->result->manifest), table_limit));
            const auto cfg = std::find_if(previous.begin(), previous.end(), [](const auto& e) { return e.path == "config.json"; });
            if (cfg == previous.end()) throw std::runtime_error("missing checkpoint configuration");
            stopped.push_back(spec);
            stopped.back().dependencies.clear();
            stopped.back().task.needs = resumed_requirements(task.needs,
                decode_manifest(read_small(job.metadata(task, task.manifest, "manifest"), table_limit)),
                decode_probes(read_small(job.metadata(task, *task.probes, "probes"), table_limit)),
                previous, impl_->scheduler.result_blob(cfg->blob));
        }
        if (stopped.empty()) {
            if (exhausted) throw std::runtime_error("training attempt limit reached");
            if (incomplete_split) throw std::runtime_error("cannot resume an incomplete training split");
            throw std::invalid_argument("no stopped training runs in this job");
        }
        JobScheduler::preview(stopped, impl_->available(names));
        job.save_selection(names);
        job.nodes = names;
        for (const auto& spec : stopped)
            if (!impl_->scheduler.resume(id, spec.task.attempt.task, spec.task.needs))
                throw std::runtime_error("training attempt limit reached");
        for (const auto& spec : job.spec.graph)
            if (impl_->scheduler.status(id, spec.task.attempt.task)->phase == TaskPhase::Pending)
                job.index(spec);
    }
    return impl_->status(id, job);
}

}  // namespace spirula::cluster
