#include "cluster/jobs/Jobs.h"
#include "cluster/jobs/JobFiles.h"
#include "core/AtomicFile.h"
#include "core/Sha256.h"

#include <cstring>
#include <iostream>
#include <limits>
#include <map>

using namespace spirula::cluster;
namespace fs = std::filesystem;

namespace {

void require(bool condition, const char* diagnostic) {
    if (!condition) throw std::runtime_error(diagnostic);
}

template<class Operation>
void capacity_refused(Operation operation, const char* diagnostic) {
    try { operation(); }
    catch (const DiskCapacityError&) { return; }
    throw std::runtime_error(diagnostic);
}

struct Scratch {
    fs::path root = spirula::reserve_file_directory(fs::temp_directory_path() / "spirula-cluster-publication");
    ~Scratch() { std::error_code ec; fs::remove_all(root, ec); }
};

Blob blob(std::string_view text) {
    spirula::Sha256 sha;
    sha.update(reinterpret_cast<const std::uint8_t*>(text.data()), text.size());
    return {sha.hex(), text.size()};
}

TaskNode train(const TaskResult& result) {
    return {{result.attempt, TaskKind::Train, blob("input manifest"), std::nullopt,
        {16, 8, 0, 1, false}, json_parse(R"({"train_config":"train.json"})")}, {}, 1};
}

void promotion(const fs::path& root) {
    const auto& profile = root;
    const auto output = root / "output";
    fs::create_directories(output);
    constexpr std::uint64_t size = 8192;
    const std::string data(size, 'c');
    const auto content = blob(data);
    const auto manifest_text = encode_manifest({{"checkpoint.ckpt", content, 0, FileRole::Checkpoint}});
    const auto manifest = blob(manifest_text);
    const TaskResult result{{"publish", "train", 1}, Outcome::Completed, manifest, {}};
    const auto fetch = [&](const Blob& requested, std::uint64_t offset, void* dst, std::size_t count) {
        require(requested.sha256 == content.sha256 || requested.sha256 == manifest.sha256, "unexpected result fetch");
        const auto& source = requested.sha256 == content.sha256 ? data : manifest_text;
        require(offset <= source.size() && count <= source.size() - offset, "result fetch exceeded its source");
        std::memcpy(dst, source.data() + offset, count);
        return count;
    };
    Store store(root / "cache", 3 * size - 1);
    const auto workspace = store.reserve({}, 2 * size);
    require(spirula::write_file_atomic(output / "local", data.data(), data.size()), "could not write local output");
    store.retain_written(workspace, fs::file_size(output / "local"));
    const JobTime now{};
    fs::path abandoned;
    {
        JobScheduler jobs(profile, now);
        jobs.add_job({train(result)});
        const NodeResources node{"worker", {TaskKind::Train}, 32, 16, 1, {}, 10, 100, 0, {}};
        require(jobs.dispatch(now, {node}).size() == 1, "missing publication assignment");
        capacity_refused([&] { jobs.prepare_result("worker", result, store, fetch); },
            "promotion ignored the extra durable copy in the owner's disk cap");
        require(!fs::exists(jobs.result_blob(content)) && jobs.status("publish", "train")->phase == TaskPhase::Active,
            "capacity refusal committed a result");
        store.set_limit(3 * size + manifest.size + encode_result(result).size());
        auto verified = jobs.prepare_result("worker", result, store, fetch);
        const auto delivery = store.reserve_output(output, size);
        jobs_detail::copy_verified(jobs.result_blob(content), content, output / "returned");
        store.written(delivery, size);
        capacity_refused([&] { store.set_limit(3 * size); },
            "materialized local, promoted or staged copies were dropped from the owner's cap");
        require(jobs.publish_result(std::move(verified)) == Receipt::Published, "constrained local publication failed");
        abandoned = jobs.result_blob(content).parent_path() / ".incoming" / "interrupted-copy.tmp";
        require(spirula::write_file_atomic(abandoned, data.data(), data.size()), "could not simulate interrupted copy");
    }
    store.clear_unpinned();
    {
        JobScheduler jobs(profile, now);
        require(!fs::exists(abandoned) && spirula::sha256_file(jobs.result_blob(content)) == content.sha256,
            "restart retained interrupted staging or lost committed content");
        require(jobs.status("publish", "train")->phase == TaskPhase::Completed &&
                jobs.publish_result(jobs.prepare_result("worker", result, store, {})) == Receipt::AlreadyPublished,
            "restart re-fetched an acknowledged result");
    }
}

struct Returned {
    std::string manifest;
    TaskResult result;
};

Returned returned(const char* task, const Manifest& files) {
    auto text = encode_manifest(files);
    const auto manifest = blob(text);
    return {std::move(text), {{"kept", task, 1}, Outcome::Completed, manifest, {}}};
}

void exact_charge(Store& store, std::uint64_t bytes, const char* diagnostic) {
    capacity_refused([&] { store.set_limit(bytes - 1); }, diagnostic);
    store.set_limit(bytes);
}

// Two results and their metadata fit the cap, but not together with both deliveries.
void cumulative_results(const fs::path& root) {
    const auto output = root / "output";
    fs::create_directories(output);
    constexpr std::uint64_t size = 8192, cap = 3 * size + size / 2;
    const std::string data_a(size, 'a'), data_b(size, 'b');
    const auto blob_a = blob(data_a), blob_b = blob(data_b);
    const auto a = returned("a", {{"checkpoint.ckpt", blob_a, 0, FileRole::Checkpoint}});
    const auto b = returned("b", {{"checkpoint.ckpt", blob_b, 0, FileRole::Checkpoint}});
    const auto shared = returned("shared", {{"checkpoint.ckpt", blob_a, 0, FileRole::Checkpoint},
                                            {"copy.ckpt", blob_a, 0, FileRole::Checkpoint}});
    std::map<std::string, std::string> contents{{blob_a.sha256, data_a}, {blob_b.sha256, data_b}};
    for (const auto* item : {&a, &b, &shared}) contents.emplace(item->result.manifest->sha256, item->manifest);
    const auto fetch = [&](const Blob& requested, std::uint64_t offset, void* dst, std::size_t count) {
        const auto found = contents.find(requested.sha256);
        require(found != contents.end(), "a durable blob was fetched again");
        require(offset <= found->second.size() && count <= found->second.size() - offset, "result fetch exceeded its source");
        std::memcpy(dst, found->second.data() + offset, count);
        return count;
    };
    const auto receipt = [](const Returned& item) { return encode_result(item.result).size(); };
    const auto kept = 2 * size + a.manifest.size() + b.manifest.size() + shared.manifest.size() + receipt(a) + receipt(b);
    const JobTime now{};
    {
        Store store(root / "cache", cap);
        JobScheduler jobs(root, now);
        const auto prepare = [&](const Returned& item) { return jobs.prepare_result("worker", item.result, store, fetch); };
        jobs.add_job({train(a.result), train(b.result), train(shared.result)});
        const NodeResources node{"worker", {TaskKind::Train}, 64, 64, 4, {}, 10, 100, 0, {}};
        require(jobs.dispatch(now, {node}).size() == 3, "missing concurrent assignments");
        auto first = prepare(a);
        auto second = prepare(b);
        contents.erase(blob_a.sha256);
        contents.erase(blob_b.sha256);
        {
            const auto delivery = store.reserve_output(output, size);
            capacity_refused([&] { store.reserve_output(output, size); },
                "promoted results awaiting publication escaped the owner's cap");
            { const auto duplicate = prepare(a); }
            require(jobs.publish_result(std::move(first)) == Receipt::Published, "first result was not published");
        }
        require(jobs.publish_result(std::move(second)) == Receipt::Published, "second result was not published");
        { const auto unpublished = prepare(shared); }
        exact_charge(store, kept, "published, abandoned or shared results were not each charged once");
    }
    const auto interrupted = root / "jobs" / "blobs" / ".incoming" / "interrupted-copy.tmp";
    require(spirula::write_file_atomic(interrupted, data_a.data(), data_a.size()), "could not simulate interrupted copy");
    {
        Store idle(root / "cache", cap);
        capacity_refused([&] { idle.set_limit(kept + size - 1); }, "a store without a scheduler ignored files kept by jobs");
    }
    {
        Store store(root / "cache", size);
        capacity_refused([&] { store.reserve({}, 1); }, "an overfull store admitted more work");
        store.set_limit(cap);
        JobScheduler jobs(root, now);
        require(jobs.status("kept", "a")->phase == TaskPhase::Completed &&
                jobs.status("kept", "shared")->phase == TaskPhase::Active, "restart changed the outstanding results");
        {
            const auto delivery = store.reserve_output(output, size);
            require(jobs.publish_result(jobs.prepare_result("worker", shared.result, store, fetch)) == Receipt::Published,
                "outstanding result was not published after restart");
            capacity_refused([&] { store.reserve_output(output, size); }, "restart dropped durable results from the owner's cap");
        }
        exact_charge(store, kept + receipt(shared), "restart did not charge each durable result once");
    }
}

void delivery_headroom(const fs::path& root) {
    const auto output = root / "target";
    fs::create_directories(output);
    constexpr auto unlimited = std::numeric_limits<std::uint64_t>::max();
    Store store(root / "cache", unlimited);
    const auto available = fs::space(output).available;
    capacity_refused([&] { store.reserve_output(output, available); }, "delivery ignored the 10 GB floor");
    if (available <= kFreeDiskFloor) return;
    const auto headroom = available - kFreeDiskFloor;
    const auto bytes = headroom - headroom / 4;
    const auto workspace = store.reserve({}, bytes);
    capacity_refused([&] { store.reserve_output(output, bytes); },
        "delivery ignored concurrent writes reserved on its volume");
    store.retain_written(workspace, 0);
    const auto delivery = store.reserve_output(output, bytes);
    capacity_refused([&] { store.reserve_output(output, bytes); },
        "deliveries independently claimed the same free space");
    capacity_refused([&] { store.reserve({}, bytes); }, "cache admission ignored the pending delivery");
    capacity_refused([&] { store.set_limit(bytes - 1); }, "delivery did not count against the owner's disk cap");
}

}  // namespace

int main() {
    try {
        const Scratch scratch;
        promotion(scratch.root / "promotion");
        cumulative_results(scratch.root / "cumulative");
        delivery_headroom(scratch.root / "delivery");
        std::cout << "Publication promotion, restart, shared disk floor and owner limit passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
