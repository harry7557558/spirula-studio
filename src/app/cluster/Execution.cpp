#include "app/cluster/Execution.h"
#include "app/cluster/Resources.h"
#include "app/cluster/Streaming.h"
#include "app/cluster/Training.h"
#include "cluster/LocalControl.h"
#include "cluster/jobs/JobFiles.h"
#include "cluster/net/Net.h"
#include "cluster/store/ManifestPaths.h"
#include "cluster/store/PathSafety.h"
#include "cluster/training/BenchmarkJobs.h"
#include "cluster/training/Capture.h"
#include "cluster/training/CaptureStages.h"
#include "cluster/training/MeshJobs.h"
#include "cluster/training/Models.h"
#include "cluster/training/PartitionStages.h"
#include "core/Ascii.h"
#include "core/AtomicFile.h"
#include "core/FileLock.h"
#include "core/HashLedger.h"
#include "core/Sha256.h"

#include <algorithm>
#include <condition_variable>
#include <limits>
#include <mutex>
#include <optional>
#include <set>
#include <tuple>

namespace spirula::cluster {
namespace {
namespace fs = std::filesystem;
using namespace jobs_detail;
using namespace std::chrono_literals;
constexpr std::size_t table_limit = 64u << 20;

std::uint64_t sum(std::uint64_t a, std::uint64_t b) {
    if (b > UINT64_MAX - a) throw std::invalid_argument("cluster input size overflow");
    return a + b;
}

Limits capped(Limits owner, const Limits& remote) {
    const auto cap = [](auto& value, const auto& limit) {
        if (limit && (!value || *value > *limit)) value = limit;
    };
    cap(owner.disk_bytes, remote.disk_bytes);
    cap(owner.ram_bytes, remote.ram_bytes);
    cap(owner.cores, remote.cores);
    if (remote.gpus) {
        if (!owner.gpus) owner.gpus = remote.gpus;
        else {
            auto& allowed = *owner.gpus;
            allowed.erase(std::remove_if(allowed.begin(), allowed.end(), [&](unsigned i) {
                return std::find(remote.gpus->begin(), remote.gpus->end(), i) == remote.gpus->end();
            }), allowed.end());
        }
    }
    return owner;
}

bool same_requirements(const Requirements& a, const Requirements& b) {
    return a.gpu == b.gpu && a.cores == b.cores && a.ram_bytes == b.ram_bytes &&
        a.disk_bytes == b.disk_bytes && a.vram_bytes == b.vram_bytes;
}

constexpr char workspace_owner[] = ".worker-owner";

fs::path workspace_storage(const fs::path& path) {
    if (path.empty()) throw std::invalid_argument("cluster storage path is empty");
    const auto absolute = fs::absolute(path);
    auto checked = absolute.root_path();
    for (const auto& part : absolute.relative_path()) {
        if (part.empty() || part == ".") continue;
        if (part == "..") {
            if (checked.has_relative_path()) checked = checked.parent_path();
            continue;
        }
        checked /= part;
        const auto status = detail::plain_status(checked);
        if (fs::is_directory(status)) continue;
        if (!fs::exists(status) && (fs::create_directory(checked) || fs::is_directory(detail::plain_status(checked))))
            continue;
        throw std::runtime_error("cluster storage must use unlinked directories");
    }
    return checked;
}

using DirectoryId = std::pair<std::uint64_t, std::uint64_t>;

DirectoryId directory_id(const fs::path& path) {
#ifdef _WIN32
    HANDLE handle = CreateFileW(path.c_str(), FILE_READ_ATTRIBUTES,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
        FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    BY_HANDLE_FILE_INFORMATION info{};
    if (handle != INVALID_HANDLE_VALUE) {
        const bool ok = GetFileInformationByHandle(handle, &info) != 0;
        CloseHandle(handle);
        if (ok && (info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) &&
            !(info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
            return {info.dwVolumeSerialNumber, (std::uint64_t(info.nFileIndexHigh) << 32) | info.nFileIndexLow};
    }
#else
    struct stat info{};
    if (::lstat(path.c_str(), &info) == 0 && S_ISDIR(info.st_mode))
        return {info.st_dev, info.st_ino};
#endif
    throw std::runtime_error("cannot identify cluster workspace directory: " + path.u8string());
}

std::string ownership(const fs::path& dir, DirectoryId owner, DirectoryId work) {
    return "spirula worker workspace v1\n" + dir.filename().u8string() + '\n' +
        std::to_string(owner.first) + ':' + std::to_string(owner.second) + '\n' +
        std::to_string(work.first) + ':' + std::to_string(work.second) + '\n';
}

bool owns_workspace(const FileLock& lease, const std::string& expected) {
    std::string text(expected.size() + 1, '\0');
#ifdef _WIN32
    DWORD count = 0;
    if (!ReadFile(reinterpret_cast<HANDLE>(lease.native_handle()), text.data(),
                  static_cast<DWORD>(text.size()), &count, nullptr))
        throw std::runtime_error("cannot read cluster workspace ownership");
#else
    ssize_t count;
    do {
        count = ::pread(static_cast<int>(lease.native_handle()), text.data(), text.size(), 0);
    } while (count < 0 && errno == EINTR);
    if (count < 0) throw std::runtime_error("cannot read cluster workspace ownership");
#endif
    return static_cast<std::size_t>(count) == expected.size() && text.compare(0, expected.size(), expected) == 0;
}

// Return true when a candidate was removed or already absent; false when
// ordinary, unowned data was left alone and charged against the disk limit.
bool reclaim_workspace(const fs::path& dir, DirectoryId owner, Store& cache) {
    if (directory_id(dir.parent_path()) != owner)
        throw std::runtime_error("cluster workspace storage has changed: " + dir.u8string());
    const auto status = detail::plain_status(dir);
    if (!fs::exists(status)) return true;
    if (fs::is_regular_file(status)) {
        cache.charge_existing(dir, fs::file_size(dir));
        return false;
    }

    const auto work = directory_id(dir);
    if (work.first != owner.first) throw std::runtime_error("cluster workspace crosses a volume: " + dir.u8string());
    const auto marker = dir / workspace_owner;
    const auto marker_status = detail::named_status(marker);
    std::optional<FileLock> lease;
    if (fs::is_regular_file(marker_status))
        lease.emplace(marker, FileLock::no_handle, FileLock::Mode::ExistingReadOnly);
    const bool owned = lease && owns_workspace(*lease, ownership(dir, owner, work));

    // Validate the entire tree before deleting anything. Never descend into
    // linked, reparse, or foreign-volume directories.
    std::vector<fs::path> entries;
    std::uint64_t bytes = 0;
    for (const auto& entry : fs::recursive_directory_iterator(dir)) {
        if (fs::is_directory(detail::plain_status(entry.path()))) {
            if (directory_id(entry.path()).first != work.first)
                throw std::runtime_error("cluster workspace crosses a volume: " + entry.path().u8string());
        } else if (!owned) bytes = sum(bytes, entry.file_size());
        if (owned && entry.path() != marker) entries.push_back(entry.path());
    }
    if (!owned) {
        cache.charge_existing(dir, bytes);
        return false;
    }

    // Remove only inspected entries, children before parents. Keep the marker
    // until last so most interruptions in cleanup can be retried.
    for (auto entry = entries.rbegin(); entry != entries.rend(); ++entry) fs::remove(*entry);
    lease.reset();
    fs::remove(marker);
    fs::remove(dir);
    return true;
}

struct WorkspaceStorage {
    struct Candidate {
        fs::path path;
        bool charged = false;
    };

    WorkspaceStorage(const fs::path& path, std::uint64_t limit)
        : root(workspace_storage(path)), id(directory_id(root)), lock(lock_path(root)),
          cache(root / "cache", limit) {
        for (const auto& entry : fs::directory_iterator(root)) {
            const auto name = entry.path().filename().u8string();
            if (name.size() == 18 && name.compare(0, 2, "w-") == 0 &&
                name.find_first_not_of("0123456789abcdef", 2) == std::string::npos)
                pending.push_back({entry.path()});
        }
        recover();
    }

    void recover(bool refresh_charges = false) {
        std::lock_guard<std::mutex> guard(mutex);
        bool blocked = false, removed = false;
        for (auto it = pending.begin(); it != pending.end();) {
            try {
                // Resample ordinary unowned data at admission, not every poll.
                const bool gone = it->charged && !refresh_charges ? !fs::exists(detail::plain_status(it->path)) :
                    reclaim_workspace(it->path, id, cache);
                if (gone) {
                    removed = true;
                    it = pending.erase(it);
                    continue;
                }
                it->charged = true;
            } catch (const std::exception&) {
                // A child has not yet closed its lease, or some of the disk
                // use could not safely be measured. Retry before advertising disk.
                cache.block_admission(true);
                it->charged = false;
                blocked = true;
            }
            ++it;
        }
        if (removed) cache.drop_missing_results();
        cache.block_admission(blocked);
    }

    void retire(const fs::path& path) {
        Candidate next{path};
        try {
            if (reclaim_workspace(path, id, cache)) return;
            next.charged = true;
        } catch (const std::exception&) {}
        std::lock_guard<std::mutex> guard(mutex);
        if (!next.charged) cache.block_admission(true);
        pending.push_back(std::move(next));
    }

    static fs::path lock_path(const fs::path& root) {
        const auto path = root / ".worker-storage.lock";
        if (fs::is_directory(detail::named_status(path)))
            throw std::runtime_error("cluster workspace lock is a directory: " + path.u8string());
        return path;
    }

    fs::path root;
    DirectoryId id;
    FileLock lock;
    Store cache;
    std::mutex mutex;
    std::vector<Candidate> pending;
};

struct Workspace {
    // A partition camera sidecar and its atomic write need 120 characters on Windows.
    explicit Workspace(std::shared_ptr<WorkspaceStorage> parent)
        : storage(std::move(parent)), root(storage->root / ("w-" + net::random_token().substr(0, 16))) {
        if (!fs::create_directory(root)) throw std::runtime_error("cluster workspace already exists");
        const auto marker = root / workspace_owner;
        try {
            const auto text = ownership(root, storage->id, directory_id(root));
            atomic_text(marker, text);
            marker_bytes = text.size();
            lease.emplace(marker, FileLock::no_handle, FileLock::Mode::ExistingReadOnly);
        } catch (...) {
            storage->retire(root);
            throw;
        }
    }
    ~Workspace() {
        lease.reset();
        storage->retire(root);
    }
    std::shared_ptr<WorkspaceStorage> storage;
    fs::path root;
    std::uint64_t marker_bytes = 0;
    std::optional<FileLock> lease;
    DiskReservation startup, writes;
};

struct Calls {
    LocalAddress endpoint;
    std::mutex mutex;
    std::condition_variable ready;
    int available = 4;  // LocalServer workers, not the trainer's larger prefetch pool.
    void fetch(const ManifestEntry& file) {
        std::unique_lock<std::mutex> lock(mutex);
        ready.wait(lock, [&] { return available != 0; });
        --available;
        lock.unlock();
        struct Release {
            Calls& owner;
            ~Release() {
                std::lock_guard<std::mutex> guard(owner.mutex);
                ++owner.available;
                owner.ready.notify_one();
            }
        } release{*this};
        const auto reply = local_call(endpoint, file.path, kFetchTimeout + 30s);
        if (reply != "ok") throw std::runtime_error("cluster input: " + reply);
    }
};

std::string diagnostic(const std::string& text) {
    if (text.size() > 4096 || text.find('\0') != std::string::npos || !valid_utf8(text))
        return "invalid child diagnostic";
    return text;
}

}  // namespace

std::unique_ptr<stream_input::Input> child_input(const fs::path& dataset) {
    const auto root = fs::current_path().parent_path();
    if (fs::canonical(dataset) != resolve_path(root, "inputs"))
        throw std::invalid_argument("training dataset is outside its assigned directory");
    auto calls = std::make_shared<Calls>();
    calls->endpoint = LocalServer::locate(root);
    return stream_dataset(dataset, decode_manifest(read_small(root / "manifest", table_limit)),
        decode_probes(read_small(root / "probes", table_limit)),
        [calls](const ManifestEntry& entry) { calls->fetch(entry); });
}

struct Execution::Impl {
    std::string name;
    std::shared_ptr<WorkspaceStorage> workspace;
    fs::path root, exe;
    mutable std::mutex mutex;
    Limits owner, remote;
    bool owner_paused, remote_paused = false;
    Store& cache;
    struct Running {
        Activity activity;
        Requirements needs;
        std::optional<unsigned> gpu;
    };
    using Key = std::tuple<std::string, std::string, unsigned>;
    std::map<Key, Running> running;

    Impl(std::string id, fs::path storage, fs::path executable, Limits limits, bool paused)
        : name(std::move(id)),
          workspace(std::make_shared<WorkspaceStorage>(storage, limits.disk_bytes.value_or(UINT64_MAX))),
          root(workspace->root), exe(std::move(executable)), owner(std::move(limits)), owner_paused(paused),
          cache(workspace->cache) {}

    Limits unspent(Limits limits) const {
        if (limits.disk_bytes)
            *limits.disk_bytes -= std::min(*limits.disk_bytes, cache.result_bytes());
        return limits;
    }

    Inventory inspect() const {
        auto info = machine_inventory(name, root, unspent(capped(owner, remote)));
        info.paused = owner_paused || remote_paused;
        info.cache = cache.usage(&info.cached);
        for (const auto& [id, run] : running) info.active.push_back(run.activity);
        return info;
    }

    void configure(const Limits& limits, bool paused, bool local) {
        std::lock_guard<std::mutex> lock(mutex);
        const auto current = capped(owner, remote).disk_bytes.value_or(UINT64_MAX);
        const auto next = (local ? capped(limits, remote) : capped(owner, limits)).disk_bytes.value_or(UINT64_MAX);
        if (local && next < current && !running.empty())
            throw std::invalid_argument("cannot lower the disk limit while this machine has assigned work");
        if (next != current) cache.set_limit(local ? next : std::max(next, cache.result_bytes()));
        (local ? owner : remote) = limits;
        (local ? owner_paused : remote_paused) = paused;
    }

    void admit(const Key& key, const Assignment& a, const Requirements& needs, bool update) {
        if (!update) workspace->recover(true);
        std::lock_guard<std::mutex> lock(mutex);
        if (!update && cache.admission_blocked())
            throw DiskCapacityError("cluster workspace cleanup is incomplete or cannot be safely inspected");
        const auto info = inspect();
        const auto& n = info.resources;
        if (a.node != name || (!update && (info.paused || running.count(key))))
            throw std::runtime_error("machine is not accepting this task");
        if (a.gpu_index.has_value() != needs.gpu || (a.gpu_index && (*a.gpu_index >= n.gpu_vram.size() ||
            !n.gpu_vram[*a.gpu_index] || n.gpu_vram[*a.gpu_index] < needs.vram_bytes)))
            throw std::runtime_error("assigned GPU is not available");
        auto disk = needs.disk_bytes, ram = needs.ram_bytes, cores = std::uint64_t(needs.cores);
        for (const auto& [id, run] : running) {
            if (update && id == key) continue;
            if (needs.gpu && run.gpu == a.gpu_index) throw std::runtime_error("assigned GPU is busy");
            disk = sum(disk, run.needs.disk_bytes);
            ram = sum(ram, run.needs.ram_bytes);
            cores += run.needs.cores;
        }
        if (disk > n.disk_bytes || ram > n.ram_bytes || cores > n.cores)
            throw std::runtime_error("task exceeds available disk, RAM or CPUs");
        running.insert_or_assign(key, Running{{a.task.attempt, {}}, needs, a.gpu_index});
    }

    Produced run(const Assignment& a, const Fetch& fetch, const std::atomic_bool& stop, const Progress& progress) {
        const auto& task = a.task;
        const bool training = task.kind == TaskKind::Train;
        const bool evaluate = task.kind == TaskKind::Evaluate;
        const bool partition = task.kind == TaskKind::PartitionSplit || task.kind == TaskKind::PartitionMerge;
        const bool streamed = training || evaluate || task.kind == TaskKind::PartitionSplit;
        const bool benchmark = task.kind == TaskKind::Benchmark;
#ifdef SS_TOOL_MESH
        const bool mesh = task.kind == TaskKind::Mesh;
#else
        constexpr bool mesh = false;
#endif
        const bool products = task.kind == TaskKind::Geometry || task.kind == TaskKind::Mask;
        const bool capture = products || task.kind == TaskKind::Extract || task.kind == TaskKind::Match ||
                             task.kind == TaskKind::Map;
        if ((!streamed && !partition && !benchmark && !capture && !mesh) || streamed != task.probes.has_value() ||
            task.manifest.size > table_limit || (task.probes && task.probes->size > table_limit) ||
            (a.checkpoint && (!training || a.checkpoint->size > table_limit)))
            throw std::invalid_argument("invalid cluster assignment");
        const Key slot{task.attempt.job, task.attempt.task, task.attempt.number};
        admit(slot, a, task.needs, false);
        struct Release {
            Impl& self;
            const Key& slot;
            ~Release() { std::lock_guard<std::mutex> guard(self.mutex); self.running.erase(slot); }
        } release{*this, slot};
        auto work = std::make_shared<Workspace>(workspace);
        const auto& attempt = work->root;
        const auto inputs = attempt / "inputs";
        fs::create_directories(inputs);
        const auto get = [&](const Blob& blob) { return cache.ensure_local(blob, fetch); };
        const auto table = read_small(*get(task.manifest), table_limit);
        const auto probes = task.probes ? read_small(*get(*task.probes), table_limit) : std::string{};
        ManifestPaths files(decode_manifest(table));
        const auto facts = task.probes ? decode_probes(probes) : ProbeTable{};
        if (mesh && (files.files().size() != 1 || files.files().front().path != "splat.ply" ||
                     files.files().front().role != FileRole::Startup))
            throw std::invalid_argument("mesh requires one startup splat.ply");
        std::string capability;
        if (!training && !evaluate && !mesh) {
            if (benchmark) capability = benchmark_capability(task);
            const auto needs = benchmark ? benchmark_requirements(capability, files.files()) :
                                           capture_requirements(task.kind, files.files());
            if (!same_requirements(task.needs, needs) ||
                (benchmark && a.gpu_index && task.settings.find("device")->as_int() != *a.gpu_index))
                throw std::invalid_argument("inconsistent task requirements");
        }
        const auto previous = a.checkpoint ? decode_manifest(read_small(*get(*a.checkpoint), table_limit)) : Manifest{};
        std::vector<Blob> keep;
        std::uint64_t staged = sum(table.size(), probes.size());
        const auto reserve = [&](const ManifestEntry& e) {
            keep.push_back(e.blob);
            staged = sum(staged, e.blob.size);
        };
        for (const auto& e : files.files()) {
            if (e.role == FileRole::View) {
                if (!facts.count(e.blob.sha256)) throw std::invalid_argument("missing view facts");
            } else if (e.role == FileRole::Startup || e.role == FileRole::Model) reserve(e);
            else throw std::invalid_argument("unexpected training input role");
        }
        for (const auto& e : previous) {
            if (e.role != FileRole::Checkpoint && e.role != FileRole::Result)
                throw std::invalid_argument("unexpected resume input role");
            reserve(e);
        }
        work->startup = cache.reserve(keep, staged);
        atomic_text(attempt / "manifest", table);
        if (streamed) atomic_text(attempt / "probes", probes);
        const auto install = [&](const fs::path& dir, const ManifestEntry& e) {
            auto path = resolve_path(dir, e.path);
            copy_verified(*get(e.blob), e.blob, path);
            restore_time(path, e.mtime_ns);
        };
        for (const auto& e : files.files()) if (e.role != FileRole::View) install(inputs, e);
#ifdef SS_TOOL_MESH
        if (mesh && !same_requirements(task.needs, mesh_requirements(files.files(), inputs / "splat.ply")))
            throw std::invalid_argument("inconsistent mesh requirements");
#endif
        fs::path resume;
        if (a.checkpoint) {
            resume = attempt / "resume";
            fs::create_directory(resume);
            for (const auto& e : previous) install(resume, e);
        }
        std::atomic_bool transfer_failed{false};
        std::optional<LocalServer> broker;
        if (streamed) broker.emplace([&](std::string_view relative) -> std::string {
            try {
                const auto* e = files.file(relative);
                if (!e || e->role != FileRole::View) throw std::invalid_argument("not an assigned view");
                install(inputs, *e);
                return "ok";
            } catch (const std::exception& e) {
                transfer_failed = true;
                return diagnostic(e.what());
            }
        });
        if (broker) broker->publish(attempt);
        const auto reserve_writes = [&](const Requirements& checked, std::uint64_t window) {
            std::set<std::string> distinct;
            auto covered = sum(staged, window);
            for (const auto& b : keep) if (distinct.insert(b.sha256).second) covered = sum(covered, b.size);
            work->writes = cache.reserve({}, checked.disk_bytes > covered ? checked.disk_bytes - covered : 0);
        };
        if (!training && !evaluate) reserve_writes(task.needs, 0);
        JsonValue options;
        const auto command = [&](const TaskSpec&, const ChildPaths& child) {
            const auto device = a.gpu_index ? cluster_device(*a.gpu_index) : std::string{};
            std::vector<std::string> argv;
            if (training || evaluate) {
                Requirements checked;
                std::uint64_t window = 0;
                argv = training_args(exe, a, child, files.files(), facts, resume, device, checked, window);
                admit(slot, a, checked, true);
                reserve_writes(checked, window);
                argv.emplace_back(evaluate ? "--cluster-evaluate" : "--cluster-input");
#ifdef SS_TOOL_MESH
            } else if (mesh) {
                argv = mesh_args(exe, task, child, files, device);
#endif
            } else if (partition) {
                argv = partition_args(exe, task, child, files);
            } else if (capture) {
                options = stage_options(child.input({}, "stage.json"));
                const auto make_args = products ? image_stage_args : sfm_stage_args;
                argv = make_args(exe, task, child, files, device, options);
            } else {
                for (const auto& e : files.files()) task_model_path(inputs, files, e.path);
                argv = {exe.u8string(), "cluster", "--measure", capability, device};
            }
            argv.emplace_back("--cpu-threads");
            argv.push_back(std::to_string(task.needs.cores));
            return argv;
        };
        std::string last;
        const auto line = [&](const std::string& text) {
            if (text.empty()) return;
            last = diagnostic(text);
            { std::lock_guard<std::mutex> lock(mutex); running.at(slot).activity.progress = last; }
            progress(last);
        };
        auto run_root = attempt / "outputs";
        ChildExit child{Outcome::Completed, 0};
        if (capability == "network" || capability == "disk") {
            fs::create_directories(run_root);
            measure_io(capability, run_root, fetch);
        } else {
            child = run_task_child(task, table, attempt, command, stop, std::chrono::steady_clock::now, {}, line,
                                   work->lease->native_handle());
        }
        broker.reset();
        if (transfer_failed) child.outcome = Outcome::InfrastructureError;
        if (!training && (stop.load() || child.outcome == Outcome::Stopped)) child.outcome = Outcome::WorkError;
        Produced out{{task.attempt, child.outcome, {}, {}}, {}, {}};
        if (child.outcome == Outcome::WorkError || child.outcome == Outcome::InfrastructureError) {
            out.result.detail = last.empty() ? "task exit " + std::to_string(child.exit_code) : last;
            return out;
        }
        HashLedger ledger(attempt / "result-hashes");
        Manifest manifest;
        if (training || evaluate) {
            run_root /= "run";
            manifest = evaluate ? evaluation_outputs(run_root, ledger) : training_outputs(run_root, child.outcome, ledger);
#ifdef SS_TOOL_MESH
        } else if (mesh) {
            manifest = mesh_outputs(task, run_root, ledger);
#endif
        } else if (partition) {
            manifest = partition_outputs(task, run_root, ledger);
        } else if (capture) {
            if (task.kind == TaskKind::Geometry) {
                for (const auto* folder : {"depths", "normals"}) {
                    const auto path = resolve_path(inputs, folder);
                    if (fs::exists(detail::plain_status(path))) fs::rename(path, run_root / folder);
                }
            }
            manifest = capture_outputs(task, options, run_root, ledger);
        } else {
            measured_rate(run_root, capability);
            manifest = build_manifest(run_root, ledger);
            if (manifest.size() != 1 || manifest.front().path != "measurement.json")
                throw std::invalid_argument("unexpected benchmark output");
            manifest.front().role = FileRole::Result;
            fs::remove_all(attempt / "scratch");
        }
        for (const auto& e : manifest) out.files.emplace(e.blob.sha256, resolve_path(run_root, e.path));
        const auto bytes = encode_manifest(manifest);
        const auto result = attempt / "results";
        atomic_text(result, bytes);
        out.result.manifest = Blob{sha256_file(result), bytes.size()};
        out.files.emplace(out.result.manifest->sha256, result);

        // The receipt keeps only the materialized workspace, not the peak training budget.
        fs::remove_all(inputs);
        if (!resume.empty()) fs::remove_all(resume);
        fs::remove(attempt / "manifest");
        fs::remove(attempt / "probes");
        work->startup.reset();
        auto retained = work->marker_bytes;
        const auto marker = attempt / workspace_owner;
        for (const auto& file : fs::recursive_directory_iterator(attempt))
            if (file.path() != marker && fs::is_regular_file(detail::plain_status(file.path())))
                retained = sum(retained, file.file_size());
        cache.retain_written(work->writes, retained);
        out.hold = std::move(work);
        return out;
    }
};

Execution::Execution(std::string name, fs::path storage, fs::path executable, Limits limits, bool paused)
    : impl_(std::make_shared<Impl>(std::move(name), std::move(storage), std::move(executable), std::move(limits), paused)) {}

Inventory Execution::inventory() const {
    impl_->workspace->recover();
    std::lock_guard<std::mutex> lock(impl_->mutex);
    auto snapshot = impl_->inspect();
    if (impl_->cache.admission_blocked()) snapshot.resources.disk_bytes = 0;
    return snapshot;
}

Store& Execution::store() { return impl_->cache; }
void Execution::configure(const Limits& limits, bool paused) { impl_->configure(limits, paused, true); }

WorkerHooks Execution::hooks() {
    return {[self = impl_] {
                self->workspace->recover();
                std::lock_guard<std::mutex> lock(self->mutex);
                // Echoing the coordinator's last limits would undo a newer resume or limit increase.
                auto snapshot = machine_inventory(self->name, self->root, self->unspent(self->owner));
                if (self->cache.admission_blocked()) snapshot.resources.disk_bytes = 0;
                snapshot.paused = self->owner_paused;
                snapshot.cache = self->cache.usage(&snapshot.cached);
                return snapshot;
            },
            [self = impl_](const Limits& limits, bool paused, std::uint64_t clear) {
                self->configure(limits, paused, false);
                if (clear) self->cache.clear_unpinned();
            },
            [self = impl_](const Assignment& offer, const Fetch& fetch, const std::atomic_bool& stop, const Progress& progress) {
                try { return self->run(offer, fetch, stop, progress); }
                catch (const std::invalid_argument& e) {
                    return Produced{{offer.task.attempt, Outcome::WorkError, {}, diagnostic(e.what())}, {}, {}};
                } catch (const std::exception& e) {
                    return Produced{{offer.task.attempt, Outcome::InfrastructureError, {}, diagnostic(e.what())}, {}, {}};
                }
            }};
}

}  // namespace spirula::cluster
