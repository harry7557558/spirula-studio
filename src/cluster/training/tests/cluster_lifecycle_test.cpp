#include "app/cluster/Coordinator.h"
#include "cluster/jobs/JobFiles.h"
#include "cluster/jobs/TaskFields.h"
#include "config/TrainConfigJson.h"
#include "core/AtomicFile.h"
#include "core/CheckpointIO.h"
#include "core/HashLedger.h"
#include "core/Sha256.h"
#include "data/JsonWrite.h"
#include "data/SceneTransform.h"

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <stdexcept>

namespace {
namespace fs = std::filesystem;
using namespace spirula::cluster;
using namespace spirula::cluster::jobs_detail;
using Type = JsonValue::Type;
constexpr std::string_view photo = "P3\n1 1\n255\n0 0 0\n";
constexpr std::string_view completed_record = R"({"status":"completed","final_checkpoint":true,"final_step":7})";

void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

struct Temp {
    fs::path root = spirula::reserve_file_directory(fs::temp_directory_path() / "spirula-cluster-lifecycle");
    ~Temp() { std::error_code ec; fs::remove_all(root, ec); }
};

struct Fixture {
    Temp temp;
    Store cache{temp.root / "cache", 1ULL << 30};
    fs::path host = temp.root / "host";

    std::string submit(Coordinator& coordinator) const {
        const auto images = temp.root / "input" / "images";
        fs::create_directories(images);
        atomic_text(images / "one.ppm", photo);
        Request run{};
        run.action = Action::Run;
        run.job_file = temp.root / "job.json";
        run.nodes = {"b"};
        atomic_text(run.job_file, R"({"dataset":"input","output":"published","runs":[{"id":"fit","config":)"
            R"({"cap_max":1000,"num_iterations":7,"steps_per_save":7,"eval_lpips":false}}]})");
        return field(coordinator.job(run), "job", Type::String).str;
    }
};

Inventory trainer(const char* name) {
    Inventory info;
    info.resources = {name, {TaskKind::Train}, 8ULL << 30, 16ULL << 30, 2, {8ULL << 30}};
    info.gpu_names = {"test device"};
    return info;
}

JsonValue task_status(Coordinator& host, const std::string& job, Action action = Action::Status) {
    Request request{};
    request.action = action;
    request.job_id = job;
    const auto report = host.job(request);
    const auto& tasks = field(report, "tasks", Type::Array).arr;
    check(tasks.size() == 1 && field(tasks.front(), "id", Type::String).str == "fit", "expected one training run");
    return tasks.front();
}

const std::string& phase(const JsonValue& task) {
    return field(task, "phase", Type::String).str;
}

TaskSpec first_offer(const HostHooks& node, const Inventory& info) {
    auto commands = node.update(info);
    check(commands.offers.size() == 1 && commands.offers.front().task.kind == TaskKind::Train,
          "missing training offer");
    return std::move(commands.offers.front().task);
}

std::string fetch_bytes(const Fetch& fetch, const Blob& blob) {
    std::string bytes(static_cast<std::size_t>(blob.size), '\0');
    check(fetch(blob, 0, bytes.data(), bytes.size()) == bytes.size(), "incomplete worker source read");
    return bytes;
}

void cancel_before_delivery() {
    Fixture t;
    const auto a = trainer("a"), b = trainer("b");
    std::string job;
    {
        Coordinator host(t.host, t.cache, "host", "test");
        const auto poll_a = host.hooks("a"), poll_b = host.hooks("b");
        poll_b.update(b);
        job = t.submit(host);
        check(poll_a.update(a).offers.empty(), "offer went to the unselected worker");
        const auto assigned = task_status(host, job);
        check(phase(assigned) == "active" && field(assigned, "node", Type::String).str == "b",
              "A's poll did not assign training to B");
        check(phase(task_status(host, job, Action::Cancel)) == "cancelled", "undelivered offer entered stopping");
        check(poll_b.update(b).offers.empty(), "B received an offer cancelled before its poll");
    }
    Coordinator recovered(t.host, t.cache, "host", "test");
    check(recovered.hooks("b").update(b).offers.empty(), "restart reissued a cancelled offer");
    check(phase(task_status(recovered, job)) == "cancelled", "restart lost the undelivered cancellation");
}

void cancel_after_delivery() {
    Fixture t;
    auto b = trainer("b");
    Coordinator host(t.host, t.cache, "host", "test");
    const auto node = host.hooks("b");
    node.update(b);
    const auto job = t.submit(host);
    const auto task = first_offer(node, b);
    check(phase(task_status(host, job, Action::Cancel)) == "stopping", "delivered offer was retired before cleanup");
    check(node.update(b).offers.empty(), "cancelled offer was sent again before the worker reported active");
    b.active.push_back({task.attempt, "training"});
    const auto commands = node.update(b);
    check(commands.offers.empty() && commands.stop.size() == 1, "active cancelled trainer was not told to stop");
    const auto& stop = commands.stop.front();
    check(stop.job == task.attempt.job && stop.task == task.attempt.task && stop.number == task.attempt.number,
          "stop addressed the wrong attempt");
    const auto fetch = node.source(task.attempt);
    const auto inputs = decode_manifest(fetch_bytes(fetch, task.manifest));
    const auto image = std::find_if(inputs.begin(), inputs.end(), [](const auto& entry) {
        return entry.path == "images/one.ppm";
    });
    check(image != inputs.end() && fetch_bytes(fetch, image->blob) == photo,
          "stopping trainer lost access to its input");
}

void write_checkpoint(const fs::path& path) {
    std::ofstream out(path, std::ios::binary);
    JsonWriter checksums(false);
    checksums.object();
    const auto member = [&](const char* name, std::string_view bytes) {
        spirula::Sha256 sha;
        ckpt::tar_write_bytes(out, name, bytes.data(), bytes.size(), &sha);
        checksums.field(name, sha.hex());
    };
    member("state.json", R"({"format_version":2,"full_resume":1,"step":7})");
    const auto tensor = ckpt::npy_header("<f4", 1) + std::string(4, '\0');
    for (const auto* name : {"world.means.npy", "world.opacities.npy", "eng.g1_means.npy", "eng.g2_means.npy"})
        member(name, tensor);
    const auto sums = checksums.end().str();
    ckpt::tar_write_bytes(out, "checksums.json", sums.data(), sums.size());
    ckpt::tar_finish(out);
    out.close();
    check(bool(out), "fixture checkpoint write failed");
}

std::string retry_upload(Fixture& t) {
    auto b = trainer("b");
    Coordinator host(t.host, t.cache, "host", "test");
    const auto node = host.hooks("b");
    node.update(b);
    const auto job = t.submit(host);
    const auto attempt = first_offer(node, b).attempt;
    b.active.push_back({attempt, "uploading"});
    node.update(b);

    const auto files = t.temp.root / "worker-output";
    fs::create_directories(files);
    TrainConfig cfg;
    cfg.num_iterations = cfg.steps_per_save = 7;
    cfg.cap_max = 1000;
    cfg.eval_lpips = cfg.keep_viewer_alive = false;
    cfg.disable_viewer = cfg.save_full_checkpoint = true;
    cfg.output_dir_prefix.clear();
    cfg.viewer_port = 0;
    JsonWriter config(false);
    config.object().field("preset", "3dgs");
    for (const auto& [key, value] : train_config_json_pairs(cfg)) config.field_raw(key, value);
    atomic_text(files / "config.json", config.end().str());
    atomic_text(files / "run.json", completed_record);
    const double center[3]{};
    atomic_text(files / "scene_transform.json", spirula::scene_transform_json({}, "none", center));
    atomic_text(files / "run.ply", "ply\nformat ascii 1.0\nelement vertex 1\nproperty float x\nproperty float y\nproperty float z\nend_header\n0 0 0\n");
    write_checkpoint(files / "run.tar");

    spirula::HashLedger hashes(t.temp.root / "worker-hashes");
    BlobFiles blobs;
    auto manifest = build_manifest(files, hashes);
    for (auto& entry : manifest) {
        entry.role = entry.path == "run.tar" ? FileRole::Checkpoint : FileRole::Result;
        blobs.emplace(entry.blob.sha256, files / entry.path);
    }
    const auto table = register_bytes(blobs, t.temp.root / "manifest", encode_manifest(manifest));
    const TaskResult result{attempt, Outcome::Completed, table, {}};
    const auto fetch = file_fetch(blobs);
    bool disconnected = false, failed = false;
    try {
        node.publish(result, [&](const Blob& blob, std::uint64_t offset, void* dst, std::size_t size) -> std::size_t {
            if (blob.sha256 == table.sha256) return fetch(blob, offset, dst, size);
            if (!offset) return fetch(blob, offset, dst, size / 2);
            disconnected = true;
            return 0;
        });
    } catch (const std::runtime_error& e) {
        if (!disconnected || std::string_view(e.what()).find("transfer disconnected") == std::string_view::npos) throw;
        failed = true;
    }
    check(failed, "interrupted upload did not report a failed transfer");
    const auto interrupted = task_status(host, job);
    const auto output = fs::weakly_canonical(t.temp.root / "published" / job / "fit" / "attempt-1");
    check(phase(interrupted) == "active" &&
          field(interrupted, "detail", Type::String).str.find("transfer disconnected") != std::string::npos &&
          field(interrupted, "output", Type::String).str.empty() && !fs::exists(output),
          "interrupted upload looked terminal or published an incomplete result");
    const auto waiting = node.update(b);
    check(waiting.offers.empty() && waiting.stop.empty(), "upload retry lost its active attempt");
    check(node.publish(result, fetch) == Receipt::Published, "upload retry did not publish");
    const auto completed = task_status(host, job);
    check(phase(completed) == "completed" && field(completed, "detail", Type::String).str.empty() &&
          fs::u8path(field(completed, "output", Type::String).str) == output &&
          read_small(output / "run.json", 4096) == completed_record,
          "retry did not complete with the worker's real output");
    check(node.publish(result, fetch) == Receipt::AlreadyPublished, "completed upload was published twice");
    return job;
}

void recover_publication(Fixture& t, const std::string& job) {
    const auto output = fs::canonical(t.temp.root / "published" / job / "fit" / "attempt-1");
    const auto run = output / "run.json";
    const auto checkpoint = spirula::sha256_file(output / "run.tar");
    const auto foreign = output.parent_path() / "attempt-1.partial" / "nested" / "sentinel";
    const auto abandoned = output.parent_path() / "attempt-1.partial-123-456" / "sentinel";
    atomic_text(foreign, "not coordinator-owned");
    atomic_text(abandoned, "unknown provenance");

    const auto restart = [&] {
        Coordinator recovered(t.host, t.cache, "host", "test");
        check(read_small(foreign, 64) == "not coordinator-owned" &&
              read_small(abandoned, 64) == "unknown provenance", "restart removed foreign staging data");
        return task_status(recovered, job);
    };
    const auto complete = [&] {
        const auto task = restart();
        check(phase(task) == "completed" &&
              fs::u8path(field(task, "output", Type::String).str) == output &&
              read_small(run, 4096) == completed_record &&
              spirula::sha256_file(output / "run.tar") == checkpoint,
              "restart lost an acknowledged result");
    };
    const auto conflict = [&] {
        const auto task = restart();
        check(phase(task) == "failed" && field(task, "output", Type::String).str.empty() &&
              field(task, "detail", Type::String).str.find("cannot recover acknowledged cluster output") != std::string::npos,
              "restart reported conflicting output as delivered");
    };

    complete();
    const auto mtime = fs::last_write_time(run);
    auto modified = std::string(completed_record);
    modified[modified.find('7')] = '8';
    atomic_text(run, modified);
    fs::last_write_time(run, mtime);
    conflict();
    check(read_small(run, 4096) == modified, "restart overwrote modified output");

    fs::remove(run);
    conflict();
    check(!fs::exists(run), "restart changed an incomplete output directory");
    atomic_text(run, completed_record);

    const auto extra = output / "extra";
    atomic_text(extra, "foreign file");
    conflict();
    check(read_small(extra, 64) == "foreign file", "restart removed an extra file");
    fs::remove(extra);
    fs::create_directory(extra);
    conflict();
    check(fs::is_directory(extra), "restart removed an extra directory");
    fs::remove(extra);

    fs::remove(run);
    fs::create_hard_link(t.temp.root / "worker-output" / "run.json", run);
    conflict();
    check(fs::hard_link_count(run) == 2, "restart replaced a linked output file");
#ifndef _WIN32
    fs::remove(run);
    fs::create_symlink(t.temp.root / "missing", run);
    conflict();
    check(fs::is_symlink(fs::symlink_status(run)), "restart replaced a dangling output link");
#endif

    fs::remove_all(output);
    fs::create_directory(output);
    conflict();
    check(fs::is_empty(output), "restart overwrote an empty destination directory");
    fs::remove(output);
    complete();  // Rebuild a missing destination from the durable result.
    complete();
}
}  // namespace

int main() {
    try {
        cancel_before_delivery();
        cancel_after_delivery();
        Fixture t;
        const auto job = retry_upload(t);
        recover_publication(t, job);
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s\n", e.what());
        return 1;
    }
    return 0;
}
