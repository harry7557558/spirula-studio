#include "app/cluster/Coordinator.h"
#include "cluster/LocalControl.h"
#include "cluster/jobs/JobFiles.h"
#include "core/AtomicFile.h"
#include "data/JsonWrite.h"

#include <atomic>
#include <cstdio>
#include <optional>
#include <stdexcept>

namespace {
namespace fs = std::filesystem;
using namespace spirula::cluster;

struct Temp {
    fs::path root = spirula::reserve_file_directory(fs::temp_directory_path() / "spirula-cluster-limits");
    ~Temp() { std::error_code ec; fs::remove_all(root, ec); }
};

void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

void recovered_measurements() {
    Temp temp;
    Store cache(temp.root / "cache", 1ULL << 30);
    const auto root = temp.root / "host";
    Inventory worker;
    worker.resources = {"node", {TaskKind::Benchmark}, 8ULL << 30, 8ULL << 30, 2, {0, 4ULL << 30}};
    worker.gpu_names = {"unused", "selected"};
    worker.gpu_drivers = {"driver-a", "driver-b"};
    worker.gpu_uuids = {"a", "b"};
    Request request{};
    request.action = Action::Benchmark;
    request.nodes = {"node"};
    request.benchmarks = {Benchmark::Train, Benchmark::Disk};
    {
        Coordinator host(root, cache, "local", "test");
        const auto node = host.hooks("node");
        node.update(worker);
        host.job(request);
        const auto work = node.update(worker);
        for (const auto& offer : work.offers)
            worker.active.push_back({offer.task.attempt, offer.task.settings.find("capability")->str});
        check(worker.active.size() == 2, "measurements did not start together");
        if (worker.active.front().progress != "disk") std::swap(worker.active.front(), worker.active.back());
    }
    {
        Coordinator host(root, cache, "local", "test");
        const auto node = host.hooks("node");
        check(node.update(worker).stop.empty(), "recovery stopped current measurements");
        for (const auto& active : worker.active) {
            const bool fail_save = active.progress == "disk";
            if (fail_save) fs::create_directory(root / "speeds.json");
            BlobFiles files;
            const auto measure = jobs_detail::register_bytes(files, temp.root / "measurement",
                "{\"capability\":\"" + active.progress + "\",\"seconds\":2,\"work\":16}");
            const auto manifest = jobs_detail::register_bytes(files, temp.root / "manifest",
                encode_manifest({{"measurement.json", measure, 0, FileRole::Result}}));
            check(node.publish({active.attempt, Outcome::Completed, manifest, {}}, file_fetch(files)) ==
                Receipt::Published, "recovered measurement did not publish");
            if (fail_save) fs::remove(root / "speeds.json");
        }
        request.action = Action::Status;
        const auto status = host.job(request);
        for (const auto& task : status.find("tasks")->arr) {
            check(task.find("phase")->str == "completed" &&
                fs::is_regular_file(fs::u8path(task.find("output")->str) / "measurement.json"),
                "a speed save failure hid the published result");
            check(task.has("speed_warning") == (task.find("capability")->str == "disk"),
                  "speed save failure was not reported separately");
        }
    }
    const auto saved = Rates(root / "speeds.json", "test").speed(worker, "train", 1);
    check(saved == 8, "restarted benchmark lost its measured GPU speed");
}

void merged_capacity() {
    Temp t;
    const auto root = t.root / "host";
    const auto work = root / "submissions" / "fit";
    const auto out = t.root / "output";
    fs::create_directories(work);
    fs::create_directories(out / "fit" / "merge" / "attempt-1");
    Store cache(t.root / "cache", 1ULL << 30);
    Inventory worker;
    worker.resources = {"worker", {TaskKind::PartitionMerge, TaskKind::Evaluate}, 256, 256, 2, {8}};
    worker.gpu_names = {"test device"};
    BlobFiles files;
    const auto model = jobs_detail::register_bytes(files, work / "model", "merged");
    const auto manifest = jobs_detail::register_bytes(files, work / "manifest",
        encode_manifest({{"merged.ply", model, 0, FileRole::Result}}));
    jobs_detail::atomic_text(work / "selection.json", "{\"nodes\":[\"worker\"],\"output\":" + json_quote(out.u8string()) + "}");
    jobs_detail::atomic_text(work / "sources", manifest.sha256 + " " + json_quote((work / "manifest").u8string()) + "\n");
    {
        JobScheduler jobs(root, {});
        TaskNode merge{{{"fit", "merge", 1}, TaskKind::PartitionMerge, manifest, {}, {16, 8}, json_parse(R"({"parts":2})")}};
        TaskNode score{{{"fit", "score", 1}, TaskKind::Evaluate, manifest, {}, {16, 8, 4, 1, true},
                        json_parse(R"({"train_config":"train.json"})")}, {"merge"}};
        jobs.add_job({merge, score});
        check(jobs.dispatch({}, {worker.resources}).size() == 1, "merge did not start");
        const TaskResult result{merge.task.attempt, Outcome::Completed, manifest, {}};
        check(jobs.publish_result(jobs.prepare_result("worker", result, cache, file_fetch(files))) == Receipt::Published,
              "merge failed to publish");
        score.task.needs.vram_bytes = 12;
        check(jobs.bind_inputs(score.task), "merged model did not bind");
    }
    Coordinator host(root, cache, "host", "test");
    const auto node = host.hooks("worker");
    check(node.update(worker).offers.empty(), "oversized evaluation dispatched");
    Request request{};
    request.action = Action::Status;
    const auto status = host.job(request);
    const auto& score = status.find("tasks")->arr.back();
    check(score.find("phase")->str == "pending" && score.find("detail")->str.find("VRAM") != std::string::npos,
          "recoverable capacity wait must keep polling and explain the VRAM shortage");
    worker.resources.gpu_vram[0] = 16;
    const auto reply = node.update(worker);
    check(reply.offers.size() == 1 && reply.offers.front().task.kind == TaskKind::Evaluate,
          "evaluation did not recover when capacity became available");
}

void rebound_map_capacity() {
    Temp t;
    const auto root = t.root / "host";
    const auto work = root / "submissions" / "capture";
    const auto out = t.root / "output";
    const auto delivered = out / "capture" / "matches" / "attempt-1";
    fs::create_directories(work);
    fs::create_directories(delivered);
    Store cache(t.root / "cache", 1ULL << 30);
    Inventory worker;
    worker.resources = {"worker", {TaskKind::Match, TaskKind::Extract, TaskKind::Map, TaskKind::Train},
                        256, 256, 2, {}};
    Request cap{};
    cap.action = Action::Limits;
    cap.limits.disk_bytes = 32;
    {
        Coordinator host(root, cache, "host", "test");
        host.hooks("worker").update(worker);
        host.control("worker", cap);
    }

    BlobFiles files;
    const auto config = jobs_detail::register_bytes(files, work / "stage.json", "{}");
    const auto inputs = jobs_detail::register_bytes(files, work / "inputs",
        encode_manifest({{"stage.json", config, 0, FileRole::Startup}}));
    const auto matches = jobs_detail::register_bytes(files, delivered / "matches.bin", "matches");
    const auto receipt = jobs_detail::register_bytes(files, work / "receipt",
        encode_manifest({{"matches.bin", matches, 0, FileRole::Result}}));
    const auto bound = jobs_detail::register_bytes(files, work / "map-inputs",
        encode_manifest({{"matches.bin", matches, 0, FileRole::Startup},
                         {"stage.json", config, 0, FileRole::Startup}}));
    jobs_detail::atomic_text(work / "selection.json",
        "{\"nodes\":[\"worker\"],\"output\":" + json_quote(out.u8string()) + "}");
    jobs_detail::atomic_text(work / "sources", inputs.sha256 + " " + json_quote((work / "inputs").u8string()) + "\n" +
        bound.sha256 + " " + json_quote((work / "map-inputs").u8string()) + "\n");
    {
        JobScheduler jobs(root, {});
        const auto stage_settings = json_parse(R"({"stage_config":"stage.json"})");
        const TaskNode match{{{"capture", "matches", 1}, TaskKind::Match, inputs, {}, {16, 8}, stage_settings}};
        const TaskNode extract{{{"capture", "extract", 1}, TaskKind::Extract, inputs, {}, {32, 8}, stage_settings}};
        TaskNode map{{{"capture", "map", 1}, TaskKind::Map, inputs, {}, {16, 8}, stage_settings}, {"matches"}};
        const TaskNode train{{{"capture", "fit", 1}, TaskKind::Train, inputs, {}, {512, 8, 1, 1, true},
                              json_parse(R"({"train_config":"train.json"})")}, {"map"}};
        jobs.add_job({match, extract, map, train});
        auto match_only = worker.resources;
        match_only.capabilities = {TaskKind::Match};
        check(jobs.dispatch({}, {match_only}).size() == 1, "matching did not start");
        const TaskResult result{match.task.attempt, Outcome::Completed, receipt, {}};
        check(jobs.publish_result(jobs.prepare_result("worker", result, cache, file_fetch(files))) == Receipt::Published,
              "match receipt did not publish");
        map.task.manifest = bound;
        map.task.needs.disk_bytes = 256;
        check(jobs.bind_inputs(map.task), "map inputs did not bind");
    }

    Coordinator host(root, cache, "host", "test");
    const auto node = host.hooks("worker");
    const auto start = node.update(worker);
    check(start.offers.size() == 1 && start.offers.front().task.kind == TaskKind::Extract,
          "the cap must admit extraction but not the rebound map");
    worker.active.push_back({start.offers.front().task.attempt, "extracting"});
    check(node.update(worker).offers.empty(), "rebound map started under its disk requirement");

    Request request{};
    request.action = Action::Status;
    const auto status = host.job(request);
    const auto& tasks = status.find("tasks")->arr;
    const auto& map = tasks.at(2);
    const auto* placement = map.find("placement");
    check(map.find("id")->str == "map" && map.find("phase")->str == "pending" &&
          map.find("detail")->str.find("disk") != std::string::npos &&
          placement && placement->find("task")->str == "map", "rebound map lost its pending disk diagnostic");
    const auto& reasons = placement->find("reasons")->arr;
    check(reasons.size() == 1 && reasons.front().find("node")->str == "worker" &&
          reasons.front().find("reason")->as_int() == static_cast<int>(PlacementReason::Disk),
          "rebound map did not report the worker's disk refusal");
    const auto& fit = tasks.at(3);
    check(fit.find("id")->str == "fit" && fit.find("phase")->str == "pending" &&
          fit.find("detail")->str.empty() && !fit.has("placement"), "waiting for map was reported as unplaceable");

    cap.limits.disk_bytes.reset();
    host.control("worker", cap);
    check(node.update(worker).offers.empty(), "map stole extraction's disk reservation");
    const auto busy = host.job(request);
    const auto& waiting = busy.find("tasks")->arr.at(2);
    check(waiting.find("phase")->str == "pending" && waiting.find("detail")->str.empty() &&
          !waiting.has("placement"), "temporary disk contention was reported as a placement error");
    const TaskResult done{worker.active.front().attempt, Outcome::WorkError, {}, "fixture finished"};
    check(node.publish(done, {}) == Receipt::Published, "extraction did not release its reservation");
    worker.active.clear();
    const auto resumed = node.update(worker);
    check(resumed.offers.size() == 1 && resumed.offers.front().task.kind == TaskKind::Map &&
          resumed.offers.front().task.manifest.sha256 == bound.sha256,
          "map did not start with its rebound inputs when disk became available");
}

void clear_across_restart() {
    Temp t;
    const auto root = t.root / "host";
    const auto profile = t.root / "worker-profile";
    const auto worker_storage = t.root / "worker" / "cache";
    fs::create_directories(root);
    fs::create_directories(profile);
    Store cache(root / "cache", 1ULL << 30);
    BlobFiles files;
    const auto blob = jobs_detail::register_bytes(files, t.root / "input", "cached input");
    const auto fetch = file_fetch(files);
    Request legacy{};
    legacy.action = Action::Pause;
    legacy.name = "worker";
    legacy.limits.disk_bytes = 128;
    jobs_detail::atomic_text(root / "machines.json",
        JsonWriter(false).object().key("machines").array().value(encode_control(legacy)).end().end().str());

    Inventory inventory;
    inventory.resources = {"worker", {}, 256, 256, 2, {}};
    std::atomic_bool quit{false};
    std::optional<std::uint64_t> applied;
    const auto hooks = [&](Store& worker_cache) {
        return WorkerHooks{[&] {
            auto snapshot = inventory;
            snapshot.cache = worker_cache.usage();
            return snapshot;
        }, [&](const Limits& limits, bool paused, std::uint64_t clear) {
            check(paused && limits.disk_bytes == 128, "legacy machine settings were lost");
            if (clear) worker_cache.clear_unpinned();
            applied = clear;
            quit.store(true);
        }, {}};
    };
    const auto poll = [&](Worker& worker, Coordinator& host) {
        applied.reset();
        quit.store(false);
        worker.local(host.hooks("worker"), quit);
        check(applied.has_value(), "worker did not receive controls");
        return *applied;
    };

    Request clear{};
    clear.action = Action::Cache;
    std::uint64_t first = 0;
    {
        Store worker_cache(worker_storage, 1ULL << 30);
        Worker worker(hooks(worker_cache), profile);
        check(worker_cache.ensure_local(blob, fetch) != nullptr, "could not fill worker cache");
        {
            Coordinator host(root, cache, "host", "test");
            host.control("worker", clear);
            check(poll(worker, host) == 0 && worker_cache.find(blob), "cache query cleared legacy worker cache");
            clear.clear_cache = true;
            host.control("worker", clear);
            first = poll(worker, host);
            check(first > 0 && !worker_cache.find(blob), "first clear left cached input behind");
            check(poll(worker, host) == 0, "first clear repeated");
            check(worker_cache.ensure_local(blob, fetch) != nullptr, "could not refill after first clear");
        }
        Coordinator host(root, cache, "host", "test");
        check(poll(worker, host) == 0 && worker_cache.find(blob), "coordinator restart erased refilled cache");
    }
    {
        Store worker_cache(worker_storage, 1ULL << 30);
        Worker worker(hooks(worker_cache), profile);
        Coordinator host(root, cache, "host", "test");
        check(worker_cache.find(blob) != nullptr, "refilled cache did not survive reopening");
        check(poll(worker, host) == 0 && worker_cache.find(blob), "worker and coordinator restart erased refilled cache");
        host.control("worker", clear);
        Inventory other = inventory;
        other.resources.id = "other";
        check(host.hooks("other").update(other).clear_cache == 0, "clear reached another worker");
        check(poll(worker, host) > first && !worker_cache.find(blob), "next clear did not remove refilled cache");
        check(worker_cache.ensure_local(blob, fetch) != nullptr, "could not refill after next clear");
        check(poll(worker, host) == 0 && worker_cache.find(blob), "next clear repeated and erased refilled cache");
    }
}

void test() {
    Temp t;
    Store cache(t.root / "cache", 1ULL << 30);
    const auto root = t.root / "host";
    Inventory worker;
    worker.resources = {"worker", {TaskKind::Train}, 8ULL << 30, 16ULL << 30, 2, {8ULL << 30}};
    worker.gpu_names = {"test device"};
    Request lower{};
    lower.action = Action::Limits;
    lower.limits.disk_bytes = 1;
    const auto reduce = [&](Coordinator& host) {
        try { host.control("worker", lower); }
        catch (const std::invalid_argument& e) {
            check(std::string_view(e.what()).find("disk") != std::string_view::npos, "wrong refusal");
            return;
        }
        throw std::runtime_error("disk cap cut into an active reservation");
    };
    {
        Coordinator host(root, cache, "local", "test");
        const auto node = host.hooks("worker");
        node.update(worker);
        fs::create_directories(t.root / "input" / "images");
        const auto put = [](const fs::path& file, std::string_view bytes) {
            check(spirula::write_file_atomic(file, bytes.data(), bytes.size()), "fixture write failed");
        };
        put(t.root / "input" / "images" / "one.ppm", "P3\n1 1\n255\n0 0 0\n");
        Request run{};
        run.action = Action::Run;
        run.job_file = t.root / "job.json";
        run.nodes = {"worker"};
        put(run.job_file, R"({"dataset":"input","runs":[{"id":"one","config":{"cap_max":1000,"eval_lpips":false}},{"id":"two","config":{"cap_max":1000,"eval_lpips":false}}]})");
        run.action = Action::Preview;
        const auto plan = host.job(run);
        const auto& tasks = plan.find("tasks")->arr;
        check(tasks.size() == 2 && tasks[0].find("transfer_bytes")->num > 0 &&
              tasks[1].find("transfer_bytes")->num == 0, "preview counted cached inputs twice");
        check(tasks[0].find("node_disk_bytes")->num == tasks[0].find("disk_bytes")->num,
              "sequential GPU tasks were charged simultaneous disk space");
        run.action = Action::Run;
        put(run.job_file, R"({"dataset":"input","runs":[{"id":"one","config":{"cap_max":1000,"num_iterations":2,"steps_per_save":2,"eval_lpips":false}}]})");
        host.job(run);
        const auto first = node.update(worker);
        check(first.offers.size() == 1, "missing assignment");
        reduce(host);
        worker.active.push_back({first.offers.front().task.attempt, "training"});
        check(!node.update(worker).limits.disk_bytes, "refused limit reached the worker");
        reduce(host);
        check(!node.update(worker).limits.disk_bytes, "active limit was persisted");
        const TaskResult result{worker.active.front().attempt, Outcome::WorkError, {}, "fixture finished"};
        check(node.publish(result, {}) == Receipt::Published, "refused disk change prevented return");
    }
    {
        Coordinator host(root, cache, "local", "test");
        const auto node = host.hooks("worker");
        worker.active.clear();
        check(!node.update(worker).limits.disk_bytes, "rejected limit survived restart");
        host.control("worker", lower);
        check(node.update(worker).limits.disk_bytes == 1, "idle worker did not get new limit");
    }
}
}  // namespace

int main() {
    try { test(); recovered_measurements(); merged_capacity(); rebound_map_capacity(); clear_across_restart(); }
    catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); return 1; }
    return 0;
}
