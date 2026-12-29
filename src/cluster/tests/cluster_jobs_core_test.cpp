#include "cluster/jobs/Jobs.h"

#include "core/AtomicFile.h"
#include "core/FileLock.h"
#include "core/Sha256.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <iostream>
#include <limits>
#include <stdexcept>

using namespace spirula::cluster;
namespace fs = std::filesystem;

namespace {

void require(bool passed, const char* why) {
    if (!passed) throw std::runtime_error(why);
}
template<class F> void refuse(F action, const char* why) {
    try { action(); } catch (const std::exception&) { return; }
    throw std::runtime_error(why);
}
Blob blob(std::string_view text) {
    spirula::Sha256 sha;
    sha.update(reinterpret_cast<const std::uint8_t*>(text.data()), text.size());
    return {sha.hex(), text.size()};
}
TaskNode task(std::string job, std::string name, std::vector<std::string> deps = {}, bool gpu = false) {
    return {{{std::move(job), std::move(name), 1}, TaskKind::Train, blob("input manifest"), std::nullopt,
             {16, 8, gpu ? 8u : 0u, 1, gpu}, json_parse(R"({"train_config":"train.json"})")}, std::move(deps), 100};
}
NodeResources node(std::string id, double speed = 10, unsigned cores = 2) {
    return {std::move(id), {TaskKind::Train}, 32, 16, cores, {8}, speed, 100, 0, {}};
}
Receipt finish(JobScheduler& jobs, Store& store, std::string_view node_id, const TaskResult& result,
               const Fetch& fetch = {}) {
    return jobs.publish_result(jobs.prepare_result(node_id, result, store, fetch));
}

struct Fixture {
    fs::path path = spirula::reserve_file_directory(fs::temp_directory_path() / "spirula-cluster-jobs-core");
    ~Fixture() { std::error_code ignored; fs::remove_all(path, ignored); }
};

void wire() {
    auto spec = task("codec", "train").task;
    spec.settings = json_parse(u8R"({"train_config":"scène/фото.json"})");
    spec.needs.disk_bytes = (std::numeric_limits<std::uint64_t>::max)();
    const auto encoded = encode_task(spec);
    const auto decoded = decode_task(encoded);
    require(decoded.needs.disk_bytes == spec.needs.disk_bytes &&
            decoded.settings.find("train_config")->str == spec.settings.find("train_config")->str,
            "task wire loses large sizes or Unicode config names");
    for (const char* invalid : {R"({})", R"({"argv":["train"]})", R"({"train_config":"C:\\local"})",
                               R"({"train_config":"../escape"})", R"({"train_config":"a/../escape"})",
                               R"({"train_config":42})", R"({"train_config":"a","train_config":"b"})",
                               R"({"iterations":1.5})", R"({"learning_rate":NaN})",
                               R"({"preset":"quality && cmd"})", R"({"cache_images":"cpu"})"}) {
        spec.settings = json_parse(invalid);
        refuse([&] { encode_task(spec); }, "unsafe task options encoded");
    }
    auto edit = [&](std::string_view old, const char* replacement) {
        auto bytes = encoded;
        const auto at = bytes.find(old);
        require(at != std::string::npos, "mutation anchor missing");
        bytes.replace(at, old.size(), replacement);
        refuse([&] { decode_task(bytes); }, "unsafe task wire accepted");
    };
    edit(R"("cores":1)", R"("cores":01)");
    edit(R"("cores":1)", R"("cores":0x10)");
    edit(R"("kind":"train")", R"("kind":"train","kind":"mesh")");
    edit(R"("settings":{)", R"("settings":{"command":"spirula",)");
    edit(R"("cores":1)", R"("cores":1e999)");
    edit(R"("cores":1)", R"("cores":Infinity)");
    edit(R"("cores":1)", R"("cores":true)");
    TaskResult stopped{spec.attempt, Outcome::Stopped, blob("checkpoint manifest"), u8"stopped — saved"};
    require(decode_result(encode_result(stopped)).detail == stopped.detail, "result detail round trip failed");
    refuse([&] { encode_result({spec.attempt, Outcome::Completed, {}, {}}); }, "completion without manifest encoded");
    refuse([&] { encode_result({spec.attempt, Outcome::WorkError, stopped.manifest, {}}); }, "work error claimed a manifest");
    refuse([&] { decode_result(encode_result(stopped) + "{}"); }, "trailing result bytes accepted");
}

void planner(const fs::path& root) {
    auto worker = node("worker");
    worker.gpu_vram = {8, 32, 0};
    worker.queue_seconds = 3;
    worker.speed = [](const TaskSpec& spec, std::optional<unsigned> gpu) {
        if (!gpu) return 20.0;
        if (spec.attempt.task == "flexible") return *gpu == 1 ? 50.0 : 25.0;
        return *gpu == 1 ? 25.0 : 100.0;
    };
    worker.allows = [](const TaskSpec& spec, std::optional<unsigned> gpu) {
        return spec.needs.gpu ? gpu && (*gpu == 1 || spec.attempt.task == "flexible") : !gpu;
    };
    worker.transfer_bytes = [](const TaskSpec& spec) { return spec.attempt.task == "gpu-one" ? 200 : 0; };

    auto disk = worker, ram = worker, cores = worker, vram = worker, unsupported = worker, policy = worker;
    disk.id = "disk"; disk.disk_bytes = 15;
    ram.id = "ram"; ram.ram_bytes = 7;
    cores.id = "cores"; cores.cores = 0;
    vram.id = "vram"; vram.gpu_vram = {0, 7};
    unsupported.id = "unsupported"; unsupported.capabilities = {TaskKind::Mesh};
    policy.id = "policy"; policy.allows = [](const TaskSpec&, std::optional<unsigned>) { return false; };
    const std::vector<NodeResources> rejected{disk, ram, cores, vram, unsupported, policy};
    const std::vector<PlacementReason> reasons{PlacementReason::Disk, PlacementReason::Ram,
        PlacementReason::Cores, PlacementReason::Vram, PlacementReason::Unsupported, PlacementReason::GpuPolicy};
    const std::vector<std::string> refusals{"disk: insufficient disk space", "ram: insufficient RAM",
        "cores: insufficient CPU cores", "vram: no enabled GPU with enough VRAM",
        "unsupported: unsupported task", "policy: eligible GPUs rejected by placement policy"};
    const auto has_refusals = [&](const std::vector<PlacementRefusal>& entries) {
        if (entries.size() != reasons.size()) return false;
        for (std::size_t i = 0; i < entries.size(); ++i)
            if (entries[i].reason != reasons[i] || entries[i].node != rejected[i].id ||
                placement_text(entries[i]) != refusals[i]) return false;
        return true;
    };

    const std::vector<TaskNode> graph{task("plan", "post", {"gpu-two", "cpu"}),
        task("plan", "gpu-one", {}, true), task("plan", "gpu-two", {}, true), task("plan", "cpu")};
    const auto plan = JobScheduler::preview(graph, {worker});
    require(plan.size() == 4 && plan[0].task.attempt.task == "gpu-one" && plan[0].gpu_index == 1u &&
            plan[0].finish_seconds == 9 && plan[0].transfer_bytes == 200 && !plan[0].estimated &&
            plan[1].task.attempt.task == "cpu" && !plan[1].gpu_index && plan[1].finish_seconds == 8 &&
            plan[2].task.attempt.task == "gpu-two" && plan[2].gpu_index == 1u && plan[2].finish_seconds == 13 &&
            plan[3].task.attempt.task == "post" && plan[3].finish_seconds == 18,
            "preview ignored GPU pinning, concurrent CPU work, capacity reuse, or dependency finish");

    auto nodes = rejected;
    nodes.push_back(worker);
    const auto gpu = JobScheduler::preview({graph[1]}, nodes);
    require(gpu.size() == 1 && gpu[0].node == worker.id && has_refusals(gpu[0].refusals),
            "preview omitted a hard-limit node or misstated its refusal");
    const std::vector<NodeResources> unavailable;
    for (const auto* candidates : {&rejected, &unavailable}) {
        bool caught = false;
        try {
            JobScheduler::preview({graph[1]}, *candidates);
        } catch (const PlacementError& e) {
            caught = true;
            const std::string_view error = e.what();
            require(e.task == "gpu-one" && !e.mixed && error.find("Cannot place gpu-one") == 0,
                    "unplaceable task lost its identity");
            require(!candidates->empty() ? has_refusals(e.refusals) &&
                    std::all_of(refusals.begin(), refusals.end(), [&](const auto& why) { return error.find(why) != error.npos; })
                    : e.refusals.empty() && error.find("selected machines are offline or paused") != error.npos,
                    "unplaceable task did not report the rejected nodes or unavailable machines");
        }
        require(caught, "impossible preview did not report a placement error");
    }
    const auto cpu = JobScheduler::preview({graph[3]}, {policy, worker});
    require(cpu.size() == 1 && cpu[0].node == worker.id && cpu[0].refusals.size() == 1 &&
            cpu[0].refusals[0].node == policy.id && cpu[0].refusals[0].reason == PlacementReason::CpuPolicy &&
            placement_text(cpu[0].refusals[0]) == "policy: CPU task rejected by placement policy",
            "CPU pinning policy was bypassed");

    auto remote = worker;
    remote.id = "remote";
    remote.queue_seconds = 0;
    remote.speed = [](const TaskSpec&, std::optional<unsigned>) { return 100.0; };
    remote.bytes_per_second = 10;
    const auto locality = JobScheduler::preview({graph[1]}, {remote, worker});
    require(locality.size() == 1 && locality[0].node == worker.id, "fast remote compute beat a faster local finish");
    auto no_network = worker;
    no_network.bytes_per_second = 0;
    const auto device = JobScheduler::preview({task("plan", "flexible", {}, true)}, {no_network});
    require(device.size() == 1 && device[0].gpu_index == 1u && device[0].finish_seconds == 5 && !device[0].estimated,
            "preview ignored per-GPU speed or required a network estimate for a cache hit");
    require(JobScheduler::preview({graph[1]}, {no_network}).front().estimated,
            "transfer with no measured link speed was not marked estimated");
    auto fallback = worker;
    fallback.speed = [](const TaskSpec&, std::optional<unsigned>) { return std::numeric_limits<double>::quiet_NaN(); };
    const auto estimate = JobScheduler::preview({graph[3]}, {fallback});
    require(estimate.size() == 1 && estimate[0].estimated && estimate[0].finish_seconds == 13,
            "unknown per-task rate did not fall back to an estimated node rate");

    auto limited = worker;
    limited.queue_seconds = 0;
    const auto check_limit = [&] {
        const auto competing = JobScheduler::preview({graph[2], graph[3]}, {limited});
        require(competing.size() == 2 && competing[0].finish_seconds == 4 && competing[1].finish_seconds == 9,
                "competing CPU and GPU tasks overlapped despite a shared resource ceiling");
    };
    limited.disk_bytes = 16;
    check_limit();
    limited.disk_bytes = worker.disk_bytes;
    limited.ram_bytes = 8;
    check_limit();
    limited.ram_bytes = worker.ram_bytes;
    limited.cores = 1;
    check_limit();

    const JobTime start{};
    JobScheduler jobs(root, start);
    jobs.add_job(graph);
    const auto offered = jobs.dispatch(start, nodes);
    require(offered.size() == 2 && offered[0].node == worker.id && offered[0].gpu_index == plan[0].gpu_index &&
            offered[0].finish_seconds == plan[0].finish_seconds && offered[0].transfer_bytes == 200 &&
            has_refusals(offered[0].refusals) && offered[1].task.attempt.task == "cpu",
            "dispatch differed from preview score, pinning, hard limits, or immediate capacity");
    const auto live = jobs.preview(start + std::chrono::seconds(2), {task("next", "next-gpu", {}, true)}, {worker});
    require(live.size() == 1 && live[0].finish_seconds == 11 && !live[0].estimated,
            "live preview ignored outstanding GPU or charged work already elapsed");
    require(jobs.dispatch(start + std::chrono::seconds(2), {worker}).empty(),
            "preview released resources or changed the journal");

    JobScheduler different_devices(root / "different-devices", start);
    different_devices.add_job({graph[2], task("plan", "flexible", {}, true)});
    const auto parallel = different_devices.dispatch(start, {worker});
    require(parallel.size() == 2 && parallel[0].gpu_index == 1u && parallel[1].gpu_index == 0u,
            "policy rejection charged an unassigned GPU");
}

void queued_devices(const fs::path& root) {
    auto worker = node("worker", 0, 3);
    worker.ram_bytes = 24;
    worker.gpu_vram = {8, 8};
    worker.speed = [](const TaskSpec&, std::optional<unsigned> gpu) {
        return !gpu || *gpu == 0 ? 100.0 : 1.0;
    };
    std::vector<std::string> planned;
    worker.transfer_bytes = [&](const TaskSpec&) { return planned.empty() ? 100 : 0; };
    worker.planned = [&](const TaskSpec& spec) { planned.push_back(spec.attempt.task); };
    auto first = task("a-active", "first", {}, true);
    auto second = task("b-waiter", "second", {}, true);
    auto cpu = task("b-waiter", "cpu");
    auto dependent = task("b-waiter", "dependent", {"second"});
    first.task.needs.disk_bytes = second.task.needs.disk_bytes = cpu.task.needs.disk_bytes = 8;

    auto same_job = first;
    same_job.task.attempt.job = second.task.attempt.job;
    auto rejected = worker;
    rejected.id = "rejected";
    rejected.gpu_vram.clear();
    rejected.allows = [](const TaskSpec&, std::optional<unsigned>) { return false; };
    rejected.planned = [](const TaskSpec&) { throw std::runtime_error("unchosen node was marked planned"); };
    const auto sequential = JobScheduler::preview({same_job, second, dependent}, {rejected, worker});
    require(sequential.size() == 3 && sequential[0].gpu_index == 0u && sequential[0].finish_seconds == 2 &&
            sequential[1].gpu_index == 0u && sequential[1].finish_seconds == 3 && sequential[1].transfer_bytes == 0 &&
            sequential[0].node_disk_bytes == 16 && sequential[1].node_disk_bytes == 16 &&
            sequential[2].finish_seconds == 4 &&
            planned == std::vector<std::string>{"first", "second", "dependent"},
            "preview chose an idle slow GPU, skipped the cache forecast, or violated dependency order");

    planned.clear();
    const auto serial_disk = JobScheduler::preview({same_job, second}, {worker});
    require(serial_disk[0].node_disk_bytes == 8 && serial_disk[1].node_disk_bytes == 8,
            "sequential tasks were counted as concurrent disk reservations");
    planned.clear();
    const auto shared_disk = JobScheduler::preview({same_job, second, cpu}, {worker});
    require(shared_disk.size() == 3 && shared_disk[1].task.attempt.task == "cpu" &&
            shared_disk[0].node_disk_bytes == 16 && shared_disk[1].node_disk_bytes == 16 &&
            shared_disk[2].node_disk_bytes == 16,
            "deferred GPU work prevented unrelated CPU work or lost its shared disk reservation");

    planned.clear();
    const JobTime start{};
    {
        JobScheduler jobs(root, start);
        jobs.add_job({first});
        const auto begun = jobs.dispatch(start, {worker});
        require(begun.size() == 1 && begun[0].gpu_index == 0u, "fast GPU not selected for first attempt");
        jobs.add_job({second, cpu, dependent});
        const auto live = jobs.preview(start + std::chrono::seconds(1), {second}, {worker});
        require(live.size() == 1 && live[0].gpu_index == 0u && live[0].finish_seconds == 3 &&
                live[0].node_disk_bytes == 8 && planned == std::vector<std::string>{"second"},
                "live preview did not compare active GPU release against the idle GPU");

        planned.clear();
        const auto deferred = jobs.dispatch(start + std::chrono::seconds(1), {worker});
        require(deferred.size() == 1 && deferred[0].task.attempt.task == "cpu" && planned.empty() &&
                jobs.status("b-waiter", "second")->phase == TaskPhase::Pending,
                "dispatch chose the slow GPU too early, blocked CPU work, or called the preview callback");
    }
    {
        JobScheduler jobs(root, start + std::chrono::seconds(3));
        const auto recovered = jobs.dispatch(start + std::chrono::seconds(3), {worker});
        require(recovered.size() == 1 && recovered[0].task.attempt.task == "second" &&
                recovered[0].gpu_index == 1u && planned.empty(),
                "an unknown replayed reservation deferred runnable work");
    }

    {
        JobScheduler jobs(root / "release", start);
        jobs.add_job({same_job, second, cpu, dependent});
        const auto offers = jobs.dispatch(start, {worker});
        require(offers.size() == 2 && offers[0].gpu_index == 0u && offers[1].task.attempt.task == "cpu",
                "same-dispatch GPU reservation did not defer the slower placement");
        Store store(root / "transfer", 1'000'000);
        require(finish(jobs, store, worker.id,
                       {offers[0].task.attempt, Outcome::WorkError, {}, "released"}) == Receipt::Published,
                "could not release the first attempt");
        const auto next = jobs.dispatch(start + std::chrono::seconds(1), {worker});
        require(next.size() == 1 && next[0].task.attempt.task == "second" && next[0].gpu_index == 0u &&
                jobs.status("b-waiter", "dependent")->phase == TaskPhase::Pending && planned.empty(),
                "deferred task did not reuse the fast GPU after release, or a dependent escaped");
    }

    for (const bool stopping : {false, true}) {
        JobScheduler jobs(root / (stopping ? "stopping" : "overrun"), start);
        jobs.add_job({first});
        require(jobs.dispatch(start, {worker}).size() == 1, "fast GPU did not start");
        if (stopping) jobs.cancel(first.task.attempt.job);
        jobs.add_job({second});
        const auto now = start + std::chrono::seconds(stopping ? 1 : 3);
        const auto live = jobs.preview(now, {second}, {worker});
        require(live.size() == 1 && live[0].gpu_index == 1u, "preview relied on an uncertain release");
        planned.clear();
        const auto fallback = jobs.dispatch(now, {worker});
        require(fallback.size() == 1 && fallback[0].gpu_index == 1u && planned.empty(),
                "dispatch waited for a stopping or overdue GPU instead of making progress");
    }
}

void scheduling(const fs::path& root) {
    const JobTime start{};
    Store store(root / "transfer", 1'000'000);
    JobScheduler jobs(root / "profile", start);
    refuse([&] { JobScheduler competing(root / "profile", start); }, "second coordinator opened the same journal");
    refuse([&] { jobs.add_job({task("cycle", "a", {"b"}), task("cycle", "b", {"a"})}); }, "cyclic graph admitted");
    refuse([&] { jobs.add_job({task("missing", "a", {"b"})}); }, "unknown dependency admitted");
    jobs.add_job({task("parallel", "gpu-a", {}, true), task("parallel", "gpu-b", {}, true),
                  task("parallel", "cpu"), task("parallel", "dependent", {"gpu-a"})});
    auto a = node("a", 30);
    auto b = node("b", 50);
    auto wrong = node("wrong", 100);
    wrong.capabilities = {TaskKind::Mesh};
    const auto offers = jobs.dispatch(start, {a, b, wrong});
    require(offers.size() == 3 && offers[0].node == "b" && offers[0].gpu_index == 0u && offers[0].estimated &&
            offers[1].node == "a" && offers[1].gpu_index == 0u && offers[2].node == "b" && !offers[2].gpu_index &&
            offers[2].task.attempt.task == "cpu", "GPU, capacity, compatibility, dependencies or finish score ignored");
    require(jobs.reconnect("impostor", offers[0].task.attempt, start) == Reconnect::Stop, "wrong peer owns attempt");
    TaskResult err{offers[0].task.attempt, Outcome::WorkError, {}, "bad synthetic input"};
    require(finish(jobs, store, "b", err) == Receipt::Published &&
            finish(jobs, store, "b", err) == Receipt::AlreadyPublished, "work error ACK is not idempotent");
    require(jobs.status("parallel", "gpu-a")->phase == TaskPhase::Failed &&
            jobs.status("parallel", "dependent")->phase == TaskPhase::Blocked &&
            jobs.dispatch(start, {a, b}).empty(), "work error retried or dependent escaped failure");

    jobs.cancel("parallel");
    for (const std::size_t i : {1u, 2u}) {
        require(finish(jobs, store, offers[i].node,
                       {offers[i].task.attempt, Outcome::InfrastructureError, {}, "cancelled"}) == Receipt::Published,
                "cancelled attempt failed to release resources");
    }

    jobs.add_job({task("retry", "one")});
    auto c = node("c", 5, 1);
    a.ram_bytes = 0;
    auto available = std::vector<NodeResources>{a, b, c};
    auto retry = jobs.dispatch(start, available);
    require(retry.size() == 1 && retry.front().node == "b", "resource rejection or retry setup failed");
    auto first = retry.front().task.attempt;
    require(finish(jobs, store, "b", {first, Outcome::InfrastructureError, {}, "transfer interrupted"}) == Receipt::Published,
            "infrastructure error not acknowledged");
    retry = jobs.dispatch(start, available);
    require(retry.size() == 1 && retry.front().node == "c" && retry.front().task.attempt.number == 2,
            "retry did not move to another node");
    first = retry.front().task.attempt;
    require(jobs.reconnect("c", first, start + kAttemptTimeout - std::chrono::seconds(1)) == Reconnect::Continue,
            "live heartbeat refused");
    a.ram_bytes = 16;
    available[0] = a;
    const auto expires = start + kAttemptTimeout * 2 - std::chrono::seconds(1);
    require(jobs.dispatch(expires - std::chrono::seconds(1), available).empty(), "heartbeat failed to renew attempt");
    retry = jobs.dispatch(expires, {a});
    const auto found = std::find_if(retry.begin(), retry.end(), [](const Assignment& offer) {
        return offer.task.attempt.job == "retry";
    });
    require(found != retry.end() && found->task.attempt.number == kMaxAttempts && found->node == "a",
            "silent attempt did not move to final node");
    require(jobs.reconnect("c", first, expires) == Reconnect::Stop, "replaced attempt revived by late heartbeat");
    require(finish(jobs, store, "c", {first, Outcome::WorkError, {}, {}}) == Receipt::Stale,
            "late work error corrupted the active replacement");
    const auto last = found->task.attempt;
    require(finish(jobs, store, "a", {last, Outcome::InfrastructureError, {}, "failed again"}) == Receipt::Published &&
            jobs.status("retry", "one")->phase == TaskPhase::Failed && jobs.dispatch(expires, {node("d")}).empty(),
            "third infrastructure attempt was not terminal");

    jobs.add_job({task("restricted", "one")});
    const auto only_b = [](const auto&, const auto& id) { return id == "b"; };
    const auto begun = jobs.dispatch(expires, {a, b}, only_b);
    require(begun.size() == 1 && begun.front().node == "b", "wrong initial worker");
    const auto later = expires + kAttemptTimeout;
    require(jobs.dispatch(later, {a}, only_b).empty(), "retry escaped the selected nodes");
    const auto recovered = jobs.dispatch(later, {a, b}, only_b);
    require(recovered.size() == 1 && recovered.front().node == "b" &&
            recovered.front().task.attempt.number == 2 &&
            jobs.reconnect("b", begun.front().task.attempt, later) == Reconnect::Stop,
            "recovered single worker could not replace its stale attempt");
}

void partition_resume(const fs::path& profile, Store& store, const Blob& manifest, const Fetch& fetch) {
    const JobTime start{};
    auto split = task("split-job", "train-split");
    split.task.kind = TaskKind::PartitionSplit;
    split.task.settings = json_parse(R"({"parts":4,"train_config":"train.json"})");
    const auto part = [](unsigned i) {
        auto node = task("split-job", "train-part-" + std::to_string(i), {"train-split"});
        node.task.settings = json_parse("{\"train_config\":\"train.json\",\"part\":" + std::to_string(i) + "}");
        return node;
    };
    auto merge = task("split-job", "train-merge", {"train-split", "train-part-0", "train-part-1", "train-part-2", "train-part-3"});
    merge.task.kind = TaskKind::PartitionMerge;
    merge.task.settings = json_parse(R"({"parts":4})");
    auto evaluate = task("split-job", "train-evaluate", {"train-merge"});
    evaluate.task.kind = TaskKind::Evaluate;
    auto worker = node("worker", 10, 1);
    worker.capabilities = {TaskKind::Train, TaskKind::PartitionSplit, TaskKind::PartitionMerge, TaskKind::Evaluate};
    const auto original = part(1).task.needs;
    auto larger = original;
    larger.disk_bytes += 8;
    larger.ram_bytes += 4;
    const auto dispatch = [&](JobScheduler& jobs, const char* expected, unsigned number = 1) {
        const auto offers = jobs.dispatch(start, {worker});
        require(offers.size() == 1 && offers[0].task.attempt.job == "split-job" &&
                offers[0].task.attempt.task == expected && offers[0].task.attempt.number == number,
                "split job dispatched the wrong task or attempt");
        return offers[0];
    };
    const auto publish = [&](JobScheduler& jobs, const Assignment& offer, Outcome outcome = Outcome::Completed) {
        require(finish(jobs, store, offer.node, {offer.task.attempt, outcome, manifest, {}}, fetch) == Receipt::Published,
                "split job could not publish a result");
    };
    const auto phase = [](JobScheduler& jobs, const char* name, TaskPhase expected, unsigned attempts) {
        const auto status = jobs.status("split-job", name);
        require(status && status->phase == expected && status->attempts == attempts,
                "split job task has the wrong phase or attempt count");
    };
    {
        JobScheduler jobs(profile, start);
        jobs.add_job({split, part(0), part(1), part(2), part(3), merge, evaluate,
                      task("split-job", "unrelated", {"train-split"})});
        jobs.add_job({task("other-job", "train")});
        jobs.cancel("other-job");
        publish(jobs, dispatch(jobs, "train-split"));
        publish(jobs, dispatch(jobs, "train-part-0"));
        require(jobs.bind_inputs(part(1).task) && jobs.bind_inputs(part(2).task), "active parts could not bind");
        const auto stopping = dispatch(jobs, "train-part-1");
        const auto interrupted = jobs.dispatch(start, {node("interrupted", 10, 1)});
        require(interrupted.size() == 1 && interrupted[0].task.attempt.task == "train-part-2",
                "retry setup dispatched the wrong part");
        const auto& failed = interrupted[0];
        require(finish(jobs, store, failed.node, {failed.task.attempt, Outcome::InfrastructureError, {}, "worker lost"}) ==
                    Receipt::Published, "part failure was not recorded");
        phase(jobs, "train-part-2", TaskPhase::Pending, 1);
        jobs.cancel("split-job");
        phase(jobs, "train-part-2", TaskPhase::Cancelled, 1);
        for (const auto* name : {"train-part-3", "train-merge", "train-evaluate"})
            phase(jobs, name, TaskPhase::Cancelled, 0);
        require(jobs.status("split-job", "train-part-2")->reactivatable,
                "cancelled partition with a retry left was not eligible for reactivation");
        publish(jobs, stopping, Outcome::Stopped);
        require(jobs.resume("split-job", "train-part-1", larger), "stopped partition was not resumable");
        phase(jobs, "train-part-2", TaskPhase::Pending, 1);
        for (const auto* name : {"train-part-3", "train-merge", "train-evaluate"})
            phase(jobs, name, TaskPhase::Pending, 0);
    }
    {
        JobScheduler jobs(profile, start);
        phase(jobs, "train-split", TaskPhase::Completed, 1);
        phase(jobs, "train-part-0", TaskPhase::Completed, 1);
        phase(jobs, "unrelated", TaskPhase::Cancelled, 0);
        require(jobs.status("other-job", "train")->phase == TaskPhase::Cancelled, "resume changed another job");
        const auto resumed = dispatch(jobs, "train-part-1", 2);
        require(resumed.checkpoint && resumed.checkpoint->sha256 == manifest.sha256,
                "resumed partition lost its checkpoint on replay");
        const auto status = jobs.status("split-job", "train-part-1");
        require(status->reservation.disk_bytes == larger.disk_bytes &&
                status->reservation.ram_bytes == larger.ram_bytes,
                "resumed attempt lost its increased reservation on replay");
        const auto registered = jobs.registered_jobs();
        const auto& needs = registered.at("split-job")[2].task.needs;
        require(needs.disk_bytes == original.disk_bytes && needs.ram_bytes == original.ram_bytes,
                "resumed reservation replaced the registered task requirements");
        publish(jobs, resumed);
        require(!jobs.bind_inputs(merge.task), "merge could bind before all parts finished");
        const auto retry = dispatch(jobs, "train-part-2", 2);
        require(!retry.checkpoint, "retried partition inherited another part's checkpoint");
        publish(jobs, retry);
        require(jobs.bind_inputs(part(3).task), "unstarted partition could not bind after replay");
        const auto fresh = dispatch(jobs, "train-part-3");
        require(!fresh.checkpoint, "unstarted partition inherited another part's checkpoint");
        publish(jobs, fresh);
        require(!jobs.bind_inputs(evaluate.task) && jobs.bind_inputs(merge.task), "merge dependencies were not restored");
        publish(jobs, dispatch(jobs, "train-merge"));
        require(jobs.bind_inputs(evaluate.task), "evaluation could not bind after merge");
        publish(jobs, dispatch(jobs, "train-evaluate"));
    }
    {
        JobScheduler jobs(profile, start);
        phase(jobs, "train-evaluate", TaskPhase::Completed, 1);
    }

    const auto exhausted_profile = profile / "exhausted";
    {
        JobScheduler jobs(exhausted_profile, start);
        jobs.add_job({split, part(0), part(1), part(2), part(3), merge, evaluate});
        publish(jobs, dispatch(jobs, "train-split"));
        const auto stopping = dispatch(jobs, "train-part-0");
        for (unsigned number = 1; number <= kMaxAttempts; ++number) {
            const auto offers = jobs.dispatch(start, {node("interrupted", 10, 1)});
            require(offers.size() == 1 && offers[0].task.attempt.task == "train-part-1" &&
                    offers[0].task.attempt.number == number, "exhaustion setup did not retry the same partition");
            const auto& offer = offers[0];
            if (number == kMaxAttempts) jobs.cancel("split-job", {offer.task.attempt});
            else require(finish(jobs, store, offer.node, {offer.task.attempt, Outcome::InfrastructureError, {}, "worker lost"}) ==
                         Receipt::Published, "partition failure was not recorded");
        }
        publish(jobs, stopping, Outcome::Stopped);
    }
    {
        JobScheduler jobs(exhausted_profile, start);
        phase(jobs, "train-part-1", TaskPhase::Cancelled, kMaxAttempts);
        require(!jobs.status("split-job", "train-part-1")->reactivatable &&
                jobs.status("split-job", "train-part-2")->reactivatable,
                "replayed cancelled partitions did not report eligibility according to their attempt limit");
        require(jobs.resume("split-job", "train-part-0"), "stopped partition with an exhausted sibling did not resume");
        publish(jobs, dispatch(jobs, "train-part-0", 2));
        dispatch(jobs, "train-part-2");
        phase(jobs, "train-part-1", TaskPhase::Cancelled, kMaxAttempts);
    }
}

void bound_work(const fs::path& profile, Store& store, const Blob& manifest, const Fetch& fetch) {
    const JobTime start{};
    const auto match = [](const char* name, std::vector<std::string> deps) {
        auto stage = task("pairs", name, std::move(deps));
        stage.task.kind = TaskKind::Match;
        stage.task.settings = json_parse(R"({"stage_config":"stage.json"})");
        return stage;
    };
    const auto plan = match("plan-pairs", {});
    auto empty = match("match-0", {"plan-pairs"});
    empty.work = 0;
    const auto filled = match("match-1", {"plan-pairs"});
    const auto rebound = match("match-2", {"plan-pairs"});
    const auto join = match("join-pairs", {"plan-pairs"});
    auto worker = node("worker");
    worker.capabilities = {TaskKind::Match};
    worker.transfer_bytes = [](const TaskSpec&) { return 0; };
    worker.speed = [](const TaskSpec& spec, std::optional<unsigned>) {
        require(spec.attempt.task != "match-0", "empty shard looked up a measured rate");
        return 10.0;
    };
    const auto preview = JobScheduler::preview({plan, empty, filled, join}, {worker});
    require(preview.size() == 4 && preview[1].task.attempt.task == "match-0" &&
            preview[1].finish_seconds == preview[0].finish_seconds && !preview[1].estimated,
            "initial exact empty shard added compute time or estimation uncertainty");
    {
        JobScheduler jobs(profile, start);
        jobs.add_job({plan, empty, filled, rebound, join});
        const auto offers = jobs.dispatch(start, {worker});
        require(offers.size() == 1 && offers.front().task.attempt.task == "plan-pairs" &&
                finish(jobs, store, worker.id, {offers.front().task.attempt, Outcome::Completed, manifest, {}}, fetch) ==
                    Receipt::Published, "could not publish the match plan");
        refuse([&] { jobs.bind_inputs(join.task, {}, 0); }, "zero work accepted for a non-shard match stage");
        refuse([&] { jobs.bind_inputs(empty.task, {}, -1); }, "negative bound work accepted");
        require(jobs.bind_inputs(empty.task, {}, 0) && jobs.bind_inputs(filled.task, {}, 40) &&
                jobs.bind_inputs(rebound.task, {}, 0) && jobs.bind_inputs(join.task),
                "could not bind exact or legacy match work");
    }
    JobScheduler jobs(profile, start);
    const auto registered = jobs.registered_jobs();
    const auto& graph = registered.at("pairs");
    require(graph[1].inputs_bound && graph[1].work == 0 && graph[2].inputs_bound && graph[2].work == 40 &&
            graph[3].inputs_bound && graph[3].work == 0 && graph[4].inputs_bound && graph[4].work == join.work,
            "journal replay lost exact or legacy work");
    auto ready = graph[3];
    ready.dependencies.clear();
    require(JobScheduler::preview({ready}, {worker}).front().finish_seconds == 0,
            "diagnostic preview rejected or inflated exact zero work");
    const auto offers = jobs.dispatch(start, {worker});
    require(offers.size() == 2 && offers[0].task.attempt.task == "match-0" && offers[0].finish_seconds == 0 &&
            offers[1].task.attempt.task == "match-1" && offers[1].finish_seconds == 4,
            "dispatch used the wrong bound pair counts or overcommitted the worker after a zero-work offer");
}

void publication(const fs::path& root) {
    const JobTime start{};
    Store store(root / "transfer", 1'000'000);
    constexpr std::string_view ckpt = "synthetic checkpoint";
    constexpr std::string_view config = "{\"iterations\":100}";
    const auto ckpt_blob = blob(ckpt), config_blob = blob(config);
    const auto manifest = encode_manifest({{"checkpoint.ckpt", ckpt_blob, 0, FileRole::Checkpoint},
                                           {"config.json", config_blob, 0, FileRole::Result}});
    const auto manifest_blob = blob(manifest);
    const auto fetch = [&](const Blob& wanted, std::uint64_t offset, void* dst, std::size_t max) {
        const std::string_view content = wanted.sha256 == ckpt_blob.sha256 ? ckpt :
            wanted.sha256 == config_blob.sha256 ? config : manifest;
        const auto view = content.substr(static_cast<std::size_t>(offset), max);
        std::memcpy(dst, view.data(), view.size());
        return view.size();
    };
    TaskResult stopped{{"stop", "train", 1}, Outcome::Stopped, manifest_blob, "saved"};
    const auto profile = root / "profile";
    {
        JobScheduler jobs(profile, start);
        jobs.add_job({task("stop", "train"), task("stop", "unsent"), task("stop", "tail", {"train"})});
        require(jobs.dispatch(start, {node("a")}).size() == 2, "initial tasks missing");
        const Attempt unsent{"stop", "unsent", 1};
        jobs.cancel("stop", {unsent, {"stop", "train", 2}, {"other-job", "train", 1}});
        const auto cancelled = jobs.status("stop", "unsent");
        require(cancelled->phase == TaskPhase::Cancelled && cancelled->attempts == 1 &&
                !jobs.active("a", unsent) && jobs.reconnect("a", unsent, start) == Reconnect::Stop &&
                finish(jobs, store, "a", {unsent, Outcome::WorkError, {}, "late result"}) == Receipt::Stale,
                "unsent attempt did not cancel immediately or still owned the reservation");
        require(jobs.active("a", stopped.attempt) &&
                jobs.reconnect("a", stopped.attempt, start) == Reconnect::Stop &&
                jobs.status("stop", "tail")->phase == TaskPhase::Cancelled, "cancel did not stop active and pending work");
        require(finish(jobs, store, "a", {stopped.attempt, Outcome::Completed, manifest_blob, {}}, fetch) == Receipt::Stale,
                "completion after cancel was accepted");
        refuse([&] { finish(jobs, store, "a", {stopped.attempt, Outcome::Stopped, {}, {}}); },
               "stop accepted without verified checkpoint");
        const auto corrupt = [&](const Blob& wanted, std::uint64_t offset, void* dst, std::size_t max) {
            const auto n = fetch(wanted, offset, dst, max);
            if (n && wanted.sha256 == ckpt_blob.sha256) static_cast<char*>(dst)[0] ^= 1;
            return n;
        };
        refuse([&] { finish(jobs, store, "a", stopped, corrupt); }, "corrupt checkpoint accepted");
        require(jobs.status("stop", "train")->phase == TaskPhase::Stopping, "failed verify altered task phase");
        require(finish(jobs, store, "a", stopped, fetch) == Receipt::Published &&
                jobs.status("stop", "train")->phase == TaskPhase::Stopped, "clean stop was not recorded");
    }
    store.clear_unpinned();
    {
        std::ofstream tail(profile / "jobs" / "journal.jsonl", std::ios::app | std::ios::binary);
        tail << "{\"op\":\"torn";
    }
    {
        JobScheduler jobs(profile, start);
        require(jobs.status("stop", "train")->phase == TaskPhase::Stopped &&
                fs::file_size(jobs.result_blob(ckpt_blob)) == ckpt.size(), "restart lost stop or evicted durable checkpoint");
        require(jobs.status("stop", "unsent")->phase == TaskPhase::Cancelled &&
                jobs.status("stop", "unsent")->attempts == 1, "restart revived the unsent attempt");
        require(finish(jobs, store, "a", stopped) == Receipt::AlreadyPublished, "lost stop ACK re-fetched blobs");
        require(jobs.resume("stop", "train", Requirements{40, 8, 0, 1, false}), "verified checkpoint not resumable");
        require(jobs.status("stop", "tail")->phase == TaskPhase::Cancelled, "non-partition resume restarted cancelled work");
        require(jobs.dispatch(start, {node("b")}).empty(), "resumed run ignored its larger checkpoint footprint");
    }
    {
        JobScheduler jobs(profile, start);
        auto target = node(u8"worker B 号");
        target.disk_bytes = 40;
        auto faster = node("other", 20);
        faster.disk_bytes = 64;
        const auto next = jobs.dispatch(start, {node("too-small"), faster, target},
            [&](const std::string& id, const std::string& n) { return id == "stop" && n != faster.id; });
        require(next.size() == 1 && next.front().node == target.id && jobs.active(target.id, next.front().task.attempt) &&
                !jobs.active(faster.id, next.front().task.attempt), "restart ignored resume capacity, selection or ownership");
        require(next.size() == 1 && next[0].task.attempt.number == 2 && next[0].checkpoint &&
                next[0].checkpoint->sha256 == manifest_blob.sha256, "resume did not use durable checkpoint on a new attempt");
        require(finish(jobs, store, "a", stopped) == Receipt::Stale, "old stop ACK accepted after replacement");
    }
    JobScheduler reopened(profile, start + kAttemptTimeout * 3);
    require(reopened.status("stop", "train")->phase == TaskPhase::Active &&
            reopened.status("stop", "train")->attempts == 2, "journal could not replay the resumed attempt");

    partition_resume(root / "partition", store, manifest_blob, fetch);
    bound_work(root / "bound-work", store, manifest_blob, fetch);
}

} // namespace

int main() {
    try {
        Fixture tmp;
        wire();
        scheduling(tmp.path / "scheduler");
        planner(tmp.path / "planner");
        queued_devices(tmp.path / "queued-devices");
        publication(tmp.path / "publication");
        std::cout << "jobs T0: strict wire, graph, planner, attempts, singleton, verified checkpoint and journal replay\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
