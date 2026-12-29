#include "app/AppPaths.h"
#include "app/cluster/Coordinator.h"
#include "app/cluster/Training.h"
#include "checkpoint/SplatPly.h"
#include "cluster/jobs/JobFiles.h"
#include "cluster/store/ManifestPaths.h"
#include "cluster/training/Capture.h"
#include "cluster/training/PartitionStages.h"
#include "config/TrainConfigJson.h"
#include "core/CheckpointIO.h"
#include "core/HashLedger.h"
#include "data/ImageDiscovery.h"
#include "data/JsonWrite.h"
#include "data/ScenePartition.h"
#include "data/SceneTransform.h"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {
namespace fs = std::filesystem;
using namespace spirula::cluster;

void require(bool ok, const char* what) {
    if (!ok) throw std::runtime_error(what);
}

template <class F> void rejects(F fn, std::string_view detail) {
    try { fn(); }
    catch (const std::exception& e) {
        if (std::string_view(e.what()).find(detail) != std::string_view::npos) return;
        throw;
    }
    throw std::runtime_error("expected rejection: " + std::string(detail));
}

void put(const fs::path& path, std::string_view bytes) {
    fs::create_directories(path.parent_path());
    require(spirula::write_file_atomic(path, bytes.data(), bytes.size()), "fixture write failed");
}

std::string get(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

struct Fixture {
    fs::path root = spirula::reserve_file_directory(fs::temp_directory_path() / "cluster-train-test");
    fs::path job = root / "job.json";
    spirula::HashLedger hashes{root / "hashes"};
    ~Fixture() { std::error_code ec; fs::remove_all(root, ec); }
};

void checkpoint(const fs::path& path, bool adam = true) {
    std::ofstream out(path, std::ios::binary);
    JsonWriter sums(false);
    sums.object();
    auto member = [&](const char* name, std::string_view bytes) {
        spirula::Sha256 sha;
        ckpt::tar_write_bytes(out, name, bytes.data(), bytes.size(), &sha);
        sums.field(name, sha.hex());
    };
    member("state.json", R"({"format_version":2,"full_resume":1,"step":7})");
    const auto tensor = ckpt::npy_header("<f4", 1) + std::string(4, '\0');
    member("world.means.npy", tensor);
    member("world.opacities.npy", tensor);
    if (adam) {
        member("eng.g1_means.npy", tensor);
        member("eng.g2_means.npy", tensor);
    }
    const auto checksums = sums.end().str();
    ckpt::tar_write_bytes(out, "checksums.json", checksums.data(), checksums.size());
    ckpt::tar_finish(out);
}

std::string stopped_run(const fs::path& run, const TrainConfig& saved) {
    std::string settings = R"({"preset":"3dgs")";
    for (const auto& [key, value] : train_config_json_pairs(saved)) settings += ',' + json_quote(key) + ':' + value;
    settings += '}';
    put(run / "config.json", settings);
    const double center[3]{};
    put(run / "scene_transform.json", spirula::scene_transform_json({}, "none", center));
    put(run / "run.json", R"({"status":"stopped","final_checkpoint":true,"final_step":7,"data":"C:\\old"})");
    put(run / "run.ply", "ply\n");
    return settings;
}

void test() {
    Fixture t;
    const auto dataset = t.root / "dataset";
    const auto work = t.root / "work";
    const auto config = R"({"num_iterations":20,"steps_per_save":5,"cap_max":1000,"eval_lpips":false,"init_ply":"seed.ply"})";
    put(dataset / "seed.ply", "ply\n");
    put(dataset / "images" / "source.ppm", "P3\n2 2\n255\n0 0 0 0 0 0 0 0 0 0 0 0\n");
    put(dataset / "images_2" / image_discovery::kDownscaleMarker, "generated\n");
    put(dataset / "images_2" / "cached.ppm", "must not be transferred\n");
    const auto make_job = [&](std::string_view settings, const char* output = "results") {
        put(t.job, "{\"dataset\":\"dataset\",\"output\":" + json_quote(output) +
            ",\"runs\":[{\"id\":\"short\",\"config\":" + std::string(settings) +
            "},{\"id\":\"longer\",\"config\":{\"num_iterations\":40,\"cap_max\":2000}}]}");
    };
    make_job("{}", "dataset/results");
    rejects([&] { (void)prepare_training(t.job, "test", work, t.hashes); }, "overlap");
    for (const auto* forbidden : {R"({"finish_command":"cmd"})", R"({"viewer_port":7007})",
                                  R"({"output_dir_name":"out"})"}) {
        make_job(forbidden);
        rejects([&] { (void)prepare_training(t.job, "test", work, t.hashes); }, "node-owned config field");
    }
    make_job(R"({"num_iterations":1.5})");
    rejects([&] { (void)prepare_training(t.job, "test", work, t.hashes); }, "wrong value");
    make_job(R"({"num_iterations":1,"num_iterations":2})");
    rejects([&] { (void)prepare_training(t.job, "test", work, t.hashes); }, "duplicate config field");
    make_job(R"({"init_ply":"../elsewhere.ply"})");
    rejects([&] { (void)prepare_training(t.job, "test", work, t.hashes); }, "unsafe path component");
    make_job(R"({"init_ply":"missing.ply"})");
    rejects([&] { (void)prepare_training(t.job, "test", work, t.hashes); }, "unlisted startup input");
    make_job(config);
    auto prepared = prepare_training(t.job, "test", work, t.hashes);
    require(prepared.graph.size() == 2 && prepared.output == t.root / "results", "wrong prepared graph/output");
    auto task = prepared.graph[0].task;
    require(task.manifest.sha256 == prepared.graph[1].task.manifest.sha256 &&
            task.probes->sha256 == prepared.graph[1].task.probes->sha256, "runs do not share the dataset snapshot");
    auto files = decode_manifest(get(prepared.inputs.at(task.manifest.sha256)));
    auto probes = decode_probes(get(prepared.inputs.at(task.probes->sha256)));
    require(std::none_of(files.begin(), files.end(), [](const auto& f) { return f.path.find("images_2/") == 0; }) &&
            get(t.root / "hashes").find("cached.ppm") == std::string::npos,
            "derived cache was hashed or included in the manifest");
    require(get(dataset / "seed.ply") == "ply\n" && fs::exists(dataset / "images_2" / "cached.ppm"),
            "preparation modified original files");

    const auto attempt = t.root / "attempt";
    const ChildPaths child{attempt / "inputs", attempt / "outputs", {}};
    fs::create_directories(child.outputs);
    for (const auto& file : files)
        if (file.role != FileRole::View) put(child.inputs / fs::u8path(file.path), get(prepared.inputs.at(file.blob.sha256)));
    Assignment offer{task, "node", 0, {}, false};
    Requirements checked;
    std::uint64_t window = 0;
    const fs::path exe(app::exe_path());
    const auto launch = [&](const fs::path& resume = {}) {
        return training_args(exe, offer, child, files, probes, resume, "0", checked, window);
    };
    const auto value = [](const auto& argv, const char* flag) -> std::string {
        const auto it = std::find(argv.begin(), argv.end(), flag);
        require(it != argv.end() && it + 1 != argv.end(), "missing training flag");
        return *(it + 1);
    };
    const auto argv = launch();
    require(value(argv, "--cache_images") == "disk" && value(argv, "--disable_viewer") == "1" &&
            value(argv, "--save_full_checkpoint") == "1" && value(argv, "--init_ply") == (child.inputs / "seed.ply").string(),
            "training argv is not pinned to local attempt");
    ++offer.task.needs.disk_bytes;
    rejects([&] { (void)launch(); }, "declared resources differ");
    offer.task.needs = task.needs;
    const auto staged_config = child.inputs / fs::u8path(task.settings.find("train_config")->str);
    constexpr std::string_view injected = R"({"finish_command":"cmd"})";
    put(staged_config, injected);
    rejects([&] { (void)launch(); }, "configuration content does not match");
    auto staged = std::find_if(files.begin(), files.end(), [&](const auto& f) {
        return f.path == task.settings.find("train_config")->str;
    });
    require(staged != files.end(), "training config missing from startup manifest");
    const auto original_blob = staged->blob;
    staged->blob = {spirula::sha256_file(staged_config), injected.size()};
    rejects([&] { (void)launch(); }, "node-owned config field finish_command");
    staged->blob = original_blob;
    put(staged_config, config);

    const auto native = child.outputs / "run";
    const auto resume = attempt / "resume";
    TrainConfig saved;
    saved.data = child.inputs.string();
    saved.output_dir_prefix = child.outputs.string();
    saved.output_dir_name = "run";
    saved.disable_viewer = saved.save_full_checkpoint = true;
    saved.num_iterations = 20;
    saved.cap_max = 1000;
    saved.init_ply = (child.inputs / "seed.ply").string();
    const auto settings = stopped_run(native, saved);
    put(native / "unrelated-secret.txt", "not a native training artifact");
    checkpoint(native / "run.tar", false);
    rejects([&] { (void)training_outputs(native, Outcome::Stopped, t.hashes); }, "no optimizer state");
    checkpoint(native / "run.tar");
    rejects([&] { (void)training_outputs(native, Outcome::Stopped, t.hashes, true); }, "not portable");
    require(get(native / "config.json") == settings, "received validation mutated an invalid result");
    const auto results = training_outputs(native, Outcome::Stopped, t.hashes);
    require(results.size() == 5, "non-native output leaked or required artifact was dropped");
    for (const auto& entry : results) put(resume / fs::u8path(entry.path), get(native / fs::u8path(entry.path)));
    const auto portable = get(resume / "config.json");
    require(portable.find("seed.ply") != std::string::npos && portable.find("dataset") == std::string::npos &&
            portable.find("outputs") == std::string::npos, "returned config has stale path");
    (void)training_outputs(resume, Outcome::Stopped, t.hashes, true);
    require(get(resume / "config.json") == portable, "received validation rewrote portable result");
    fs::remove_all(native);

    const auto archive = resume / "run.tar";
    auto corrupt = get(archive);
    {
        std::ifstream in(archive, std::ios::binary);
        const auto members = ckpt::tar_index(in);
        const auto moment = std::find_if(members.begin(), members.end(),
            [](const auto& member) { return member.name == "eng.g1_means.npy"; });
        require(moment != members.end(), "fixture lacks an optimizer member");
        corrupt.at(moment->data_offset + moment->size - 1) ^= 1;
    }
    put(archive, corrupt);
    rejects([&] { (void)training_outputs(resume, Outcome::Stopped, t.hashes, true); }, "damaged checkpoint");
    rejects([&] { (void)launch(resume); }, "eng.g1_means.npy");
    checkpoint(archive);
    const auto resumed = launch(resume);
    require(value(resumed, "--resume") == (resume / "run.tar").string() &&
            value(resumed, "--init_ply") == (child.inputs / "seed.ply").string() &&
            std::find(resumed.begin(), resumed.end(), "--num_iterations") == resumed.end(),
            "resume did not rebase paths or is overriding saved schedule");
    put(resume / "run.json", R"({"status":"completed","final_checkpoint":true,"final_step":20,"early_stopped":false,"best_validation_step":7,"final_checkpoint_step":7})");
    const auto best = training_outputs(resume, Outcome::Completed, t.hashes, true);
    require(std::any_of(best.begin(), best.end(), [](const auto& f) {
        return f.role == FileRole::Checkpoint && f.path == "run.tar";
    }), "normal completion dropped the restored validation checkpoint");
    put(resume / "run.json", R"({"status":"completed","final_checkpoint":true,"final_step":20,"best_validation_step":7})");
    rejects([&] { (void)training_outputs(resume, Outcome::Completed, t.hashes, true); }, "does not match");
    put(resume / "run.json", R"({"status":"stopped","final_checkpoint":true,"final_step":20,"best_validation_step":7,"final_checkpoint_step":7})");
    rejects([&] { (void)training_outputs(resume, Outcome::Stopped, t.hashes, true); }, "invalid restored");
    put(resume / "config.json", settings);
    rejects([&] { (void)launch(resume); }, "not portable");
}

void test_independent_resume() {
    Fixture t;
    put(t.root / "dataset/images/source.ppm", "P6\n2 1\n255\nabcdef");
    put(t.job, R"({"dataset":"dataset","runs":[
        {"id":"exhausted","config":{"eval_lpips":false,"cap_max":1000,"num_iterations":20}},
        {"id":"eligible","config":{"eval_lpips":false,"cap_max":1000,"num_iterations":40}}
    ]})");
    Store store(t.root / "cache", 1ULL << 30);
    Coordinator host(t.root / "host", store, "host", "test");
    const auto node = host.hooks("worker");
    Inventory worker;
    worker.resources = {"worker", {TaskKind::Train}, 32ULL << 30, 32ULL << 30, 16, {8ULL << 30, 8ULL << 30}};
    worker.gpu_names = {"test", "test"};
    node.update(worker);

    Request run{};
    run.action = Action::Run;
    run.nodes = {"worker"};
    run.job_file = t.job;
    const auto submitted = host.job(run);
    const auto* job_id = submitted.find("job");
    require(job_id && !job_id->str.empty(), "training submission has no job ID");
    Request job{};
    job.job_id = job_id->str;

    const auto initial = node.update(worker);
    require(initial.offers.size() == 2, "independent training runs were not both assigned");
    const auto initial_attempt = [&](const std::string& name) {
        for (const auto& offer : initial.offers) {
            const auto& attempt = offer.task.attempt;
            if (attempt.job == job.job_id && attempt.task == name && attempt.number == 1) return attempt;
        }
        throw std::runtime_error("missing initial training attempt: " + name);
    };
    const auto one = initial_attempt("eligible");
    auto three = initial_attempt("exhausted");
    worker.active = {{one, {}}};
    const auto next_offer = [&](const std::string& name, unsigned number) {
        auto commands = node.update(worker);
        require(commands.offers.size() == 1, "expected exactly one training offer");
        auto& offer = commands.offers.front();
        const auto& attempt = offer.task.attempt;
        require(attempt.job == job.job_id && attempt.task == name && attempt.number == number,
                "unexpected training run or attempt was assigned");
        return std::move(offer);
    };
    for (unsigned n = 2; n <= kMaxAttempts; ++n) {
        require(node.publish({three, Outcome::InfrastructureError, {}, "worker interrupted"}, {}) == Receipt::Published,
                "infrastructure retry was not accepted");
        three = next_offer("exhausted", n).task.attempt;
    }

    const auto publish_stop = [&](const Attempt& attempt, int iterations) {
        const auto child = t.root / attempt.task / std::to_string(attempt.number);
        TrainConfig saved;
        saved.data = (child / "inputs").string();
        saved.output_dir_prefix = (child / "outputs").string();
        saved.output_dir_name = "run";
        saved.disable_viewer = saved.save_full_checkpoint = true;
        saved.eval_lpips = false;
        saved.num_iterations = iterations;
        saved.cap_max = 1000;
        fs::create_directories(child / "inputs");
        const auto output = child / "outputs/run";
        stopped_run(output, saved);
        checkpoint(output / "run.tar");
        const auto files = training_outputs(output, Outcome::Stopped, t.hashes);
        BlobFiles sources;
        for (const auto& file : files) sources.emplace(file.blob.sha256, output / fs::u8path(file.path));
        const auto manifest = jobs_detail::register_bytes(sources, child / "manifest", encode_manifest(files));
        require(node.publish({attempt, Outcome::Stopped, manifest, {}}, file_fetch(sources)) == Receipt::Published,
                "verified stopped run was not accepted");
        return manifest;
    };
    job.action = Action::Cancel;
    host.job(job);
    const auto exhausted = publish_stop(three, 20);
    const auto eligible = publish_stop(one, 40);
    require(exhausted.sha256 != eligible.sha256, "stopped runs must have distinct manifests");
    worker.active.clear();

    const auto require_stopped = [](const JsonValue& status, const std::string& name, unsigned attempt) {
        const auto* tasks = status.find("tasks");
        require(tasks && tasks->arr.size() == 2, "independent run disappeared from job status");
        for (const auto& task : tasks->arr) {
            const auto* id = task.find("id");
            if (!id || id->str != name) continue;
            const auto* phase = task.find("phase");
            const auto* number = task.find("attempt");
            require(phase && phase->str == "stopped" && number && number->as_int() == attempt,
                    "stopped run changed phase or attempt");
            return;
        }
        throw std::runtime_error("stopped run disappeared: " + name);
    };
    job.action = Action::Status;
    const auto stopped = host.job(job);
    require_stopped(stopped, "exhausted", kMaxAttempts);
    require_stopped(stopped, "eligible", 1);
    job.action = Action::Resume;
    require_stopped(host.job(job), "exhausted", kMaxAttempts);
    const auto resumed = next_offer("eligible", 2);
    require(resumed.checkpoint && resumed.checkpoint->sha256 == eligible.sha256 &&
            resumed.checkpoint->size == eligible.size, "resume did not offer the eligible run's verified manifest");
    const auto source = node.source(resumed.task.attempt);
    std::string table(eligible.size, '\0');
    require(source(eligible, 0, table.data(), table.size()) == table.size() &&
            table == get(t.root / "eligible/1/manifest"), "resumed worker cannot fetch its checkpoint manifest");

    job.action = Action::Cancel;
    host.job(job);
    publish_stop(resumed.task.attempt, 40);
    job.action = Action::Resume;
    host.job(job);
    const auto last = next_offer("eligible", kMaxAttempts);
    job.action = Action::Cancel;
    host.job(job);
    publish_stop(last.task.attempt, 40);

    job.action = Action::Resume;
    rejects([&] { host.job(job); }, "attempt limit");
    require(node.update(worker).offers.empty(), "all-exhausted resume queued work");
    job.action = Action::Status;
    const auto still_stopped = host.job(job);
    require_stopped(still_stopped, "exhausted", kMaxAttempts);
    require_stopped(still_stopped, "eligible", kMaxAttempts);
}

void test_split() {
    Fixture t;
    const auto work = t.root / "work";
    put(t.root / "dataset/images/source.ppm", "P6\n2 1\n255\nabcdef");
    const auto prepare = [&](int parts, const std::string& extra, const std::string& run) {
        put(t.job, "{\"dataset\":\"dataset\",\"split_parts\":" + std::to_string(parts) +
            ",\"runs\":[{\"id\":\"fit\",\"config\":{\"num_iterations\":20,\"cap_max\":1000,\"eval_lpips\":false" +
            extra + "}}" + run + "]}");
        return prepare_training(t.job, "split", work, t.hashes);
    };
    rejects([&] { prepare(1, "", ""); }, "split_parts");
    rejects([&] { prepare(255, "", ""); }, "invalid integer");
    rejects([&] { prepare(2, "", R"(,{"id":"second","config":{}})"); }, "exactly one");
    rejects([&] { prepare(2, R"(,"partition":"own.json","partition_part":0)", ""); }, "unpartitioned run");
    put(t.root / "dataset/model/cameras.txt", "# cameras\n");
    auto job = prepare(2, R"(,"data_format":"colmap","colmap_recon_dir":"model")", "");
    const auto& graph = job.graph;
    require(graph.size() == 5 && graph[0].task.kind == TaskKind::PartitionSplit && !graph[0].task.needs.gpu &&
            graph[3].task.kind == TaskKind::PartitionMerge && !graph[3].task.needs.gpu &&
            graph[3].dependencies == std::vector<std::string>{"fit-split", "fit-part-0", "fit-part-1"} &&
            graph[4].task.kind == TaskKind::Evaluate && graph[4].dependencies == std::vector<std::string>{"fit-merge"},
            "split job could merge early or evaluate a part");
    const auto& split_task = graph[0].task;
    const ChildPaths staged{t.root / "staged/inputs", t.root / "staged/outputs", {}};
    fs::create_directories(staged.outputs);
    const ManifestPaths split_files(decode_manifest(get(job.inputs.at(split_task.manifest.sha256))));
    for (const auto& file : split_files.files())
        if (file.role == FileRole::Startup) put(staged.inputs / file.path, get(job.inputs.at(file.blob.sha256)));
    const auto args = partition_args(app::exe_path(), split_task, staged, split_files);
    const auto flag = std::find(args.begin(), args.end(), "--cluster-input");
    require(flag != args.end() && flag + 1 != args.end(), "split omitted dataset selection");
    const auto cfg = split_training_config(staged.inputs / *(flag + 1));
    require(cfg.data_format == "colmap" && cfg.colmap_recon_dir == "model", "split selected a different reconstruction");
    const auto split = t.root / "split";
    put(split / "partition.json", R"({"binary":"partition.bin","num_parts":2})");
    put(split / "partition.bin", "table");
    auto product = std::make_shared<Product>(read_product(TaskKind::PartitionSplit, split, build_manifest(split, t.hashes)));
    for (const auto& file : product->files) job.inputs.emplace(file.blob.sha256, split / file.path);
    const auto part = bind_capture(graph[2].task, job.inputs, work, {product}).value();
    const auto ready = work / "ready-fit-part-1";
    const auto files = decode_manifest(get(ready / "manifest"));
    const ChildPaths child{t.root / "inputs", t.root / "outputs", {}};
    fs::create_directories(child.outputs);
    for (const auto& file : files)
        if (file.role != FileRole::View) put(child.inputs / file.path, get(job.inputs.at(file.blob.sha256)));
    Requirements checked;
    std::uint64_t window = 0;
    const auto argv = training_args(app::exe_path(), {part, "worker", 0, {}, false}, child, files,
                                    decode_probes(get(ready / "probes")), {}, "0", checked, window);
    const auto has = [&](const char* key, const std::string& value) {
        const auto it = std::find(argv.begin(), argv.end(), key);
        return it != argv.end() && it + 1 != argv.end() && it[1] == value;
    };
    require(has("--partition", (child.inputs / ".spirula-cluster" / "partition.json").string()) &&
            has("--partition_part", "1") && has("--num_iterations", "20"), "part changed the requested schedule or path");
    const auto run = t.root / "run";
    put(run / "config.json", R"({"partition":".spirula-cluster/partition.json","partition_part":1,"save_only_latest_checkpoint":false})");
    put(run / "run.json", R"({"status":"completed","final_checkpoint":true,"final_step":20,"final_checkpoint_step":7})");
    put(run / "scene_transform.json", "{}");
    put(run / "run_step-000000007.ply", "best");
    put(run / "run_step-000000020.ply", "last");
    put(run / "run_step-000000007.tar", "state");
    const auto cameras = "roi-cameras-" + std::string(64, 'a') + ".bin";
    put(run / cameras, "cameras");
    const auto outputs = build_manifest(run, t.hashes);
    const auto selected = part_model(part, run, outputs);
    const ManifestPaths inputs(selected);
    require(selected.size() == 3 && inputs.file("parts/1/scene_transform.json") && inputs.file("parts/1/" + cameras) &&
            inputs.file("parts/1/run.ply") && inputs.file("parts/1/run.ply")->blob.sha256 ==
            spirula::sha256_file(run / "run_step-000000007.ply"), "merge did not receive only the restored model and companions");
    rejects([&] { part_model(graph[1].task, run, outputs); }, "another partition");
    const auto scores = t.root / "scores";
    put(scores / "metrics.json", R"({"num_eval_images":0})");
    rejects([&] { evaluation_outputs(scores, t.hashes); }, "no scored images");
    put(scores / "metrics.json", R"({"num_eval_images":2,"psnr":[23],"avg_psnr":23})");
    rejects([&] { evaluation_outputs(scores, t.hashes); }, "invalid merged evaluation");
}

void largest_merge() {
    Fixture t;
    const auto work = t.root / std::string(78, 'w');
    const ChildPaths child{work / "inputs", work / "outputs", {}};
    fs::create_directories(child.outputs);
    spirula::ScenePartition p;
    p.num_parts = p.options.parts = 254;
    p.options.roi_region = "off";
    p.ring.resize(p.num_parts);
    p.part_points.resize(p.num_parts);
    p.frame_centers.resize(3 * p.num_parts);
    spirula::SplatCloud cloud;
    cloud.num = 1;
    cloud.means = cloud.scales = cloud.features_dc = {0, 0, 0};
    cloud.quats = {1, 0, 0, 0};
    cloud.opacities = {0};
    const double center[3]{};
    const auto transform = spirula::scene_transform_json({}, "none", center);
    for (int i = 0; i < p.num_parts; ++i) {
        p.frame_label.push_back(i);
        p.frame_names.push_back(std::to_string(i) + ".jpg");
        const auto folder = child.inputs / "parts" / std::to_string(i);
        put(folder / "scene_transform.json", transform);
        spirula::write_splat_ply(cloud, (folder / "run.ply").string());
    }
    spirula::write_partition(p, (child.inputs / "partition.json").string(), "");
    auto files = build_manifest(child.inputs, t.hashes);
    for (auto& file : files) file.role = FileRole::Startup;
    TaskSpec merge;
    merge.kind = TaskKind::PartitionMerge;
    merge.settings = json_parse(R"({"parts":254})");
    const auto argv = partition_args(app::exe_path(), merge, child, ManifestPaths(std::move(files)));
    std::size_t chars = 0;
    int parts = 0;
    for (auto it = argv.begin(); it != argv.end(); ++it) {
        chars += it->size() + 3;
        if (*it != "--part") continue;
        require(argv.end() - it >= 3 && fs::equivalent(child.outputs / it[2], child.inputs / "parts" / it[1]),
                "merge argument did not resolve to its assigned part");
        ++parts;
    }
    require(parts == 254 && chars < 32767, "merge exceeds the Windows command line");
}

void test_lpips() {
    Fixture t;
    const auto work = t.root / "work";
    const auto models = t.root / "weights";
    const auto cache = (t.root / "empty-cache").string();
#ifdef _WIN32
    require(_putenv_s("SS_NO_AUTO_FETCH", "1") == 0 && _putenv_s("LOCALAPPDATA", cache.c_str()) == 0,
            "could not isolate the model cache");
#else
    require(setenv("SS_NO_AUTO_FETCH", "1", 1) == 0 && setenv("XDG_CACHE_HOME", cache.c_str(), 1) == 0,
            "could not isolate the model cache");
#endif
    put(t.root / "dataset" / "seed.ply", "ply\n");
    const std::string config = R"({"num_iterations":20,"cap_max":1000,"init_ply":"seed.ply","eval_mode":"interval")";
    const auto run = [&](const char* id, std::string extra = {}) {
        return "{\"id\":" + json_quote(id) + ",\"config\":" + config + extra + "}}";
    };
    const auto job = [&](const std::string& runs) {
        put(t.job, "{\"dataset\":\"dataset\",\"runs\":[" + runs + "]}");
        return prepare_training(t.job, "lpips", work, t.hashes);
    };
    const auto relative = run("relative", R"(,"lpips_checkpoints":"weights")");
    const auto model_count = [](const Manifest& files) {
        return std::count_if(files.begin(), files.end(), [](const auto& file) { return file.role == FileRole::Model; });
    };
    const auto manifest = [](const PreparedJob& prepared, std::size_t index) {
        return decode_manifest(get(prepared.inputs.at(prepared.graph[index].task.manifest.sha256)));
    };
#ifndef SS_HAVE_LPIPS
    const auto prepared = job(relative);
    require(model_count(manifest(prepared, 0)) == 0, "build without LPIPS attempted to stage model weights");
#else
    rejects([&] { (void)job(run("default")); }, "may not download");
    put(models / "alexnet-owt-7be5be79.pth", "alex backbone");
    put(models / "alex.pth", "alex linear");
    put(models / "vgg16-397923af.pth", "vgg backbone");
    rejects([&] { (void)job(relative); }, "lpips-v0.1-vgg.pth");
    fs::create_hard_link(models / "alex.pth", models / "vgg.pth");
    rejects([&] { (void)job(relative); }, "linked");
    fs::remove(models / "vgg.pth");
    put(models / "vgg.pth", "vgg linear");

    const auto prepared = job(relative + ',' +
        run("absolute", ",\"lpips_checkpoints\":" + json_quote(models.u8string())) + ',' +
        run("disabled", R"(,"eval_lpips":false,"lpips_checkpoints":"not-needed")"));
    const auto& task = prepared.graph[0].task;
    require(task.manifest.sha256 == prepared.graph[1].task.manifest.sha256,
            "relative and absolute overrides did not share one model snapshot");
    auto files = manifest(prepared, 0);
    require(model_count(files) == 4 && model_count(manifest(prepared, 2)) == 0 &&
            task.needs.disk_bytes > prepared.graph[2].task.needs.disk_bytes,
            "LPIPS dependencies were not charged only to the runs using them");
    const auto entry = std::find_if(files.begin(), files.end(), [](const auto& file) {
        return file.role == FileRole::Model && file.path.find("/lpips-v0.1-alex.pth") != std::string::npos;
    });
    require(entry != files.end() && prepared.inputs.at(entry->blob.sha256) == models / "alex.pth",
            "the upstream linear filename did not resolve to the canonical model entry");
    const auto reference = fs::u8path(entry->path).parent_path().generic_u8string();
    const auto startup = std::find_if(files.begin(), files.end(),
        [&](const auto& file) { return file.path == task.settings.find("train_config")->str; });
    require(startup != files.end(), "training config missing from startup manifest");
    const auto config_bytes = get(prepared.inputs.at(startup->blob.sha256));
    const auto startup_config = json_parse(config_bytes);
    const auto* lpips_field = startup_config.find("lpips_checkpoints");
    require(lpips_field && lpips_field->str == reference, "training config leaked the coordinator's override");
    const auto probes = decode_probes(get(prepared.inputs.at(task.probes->sha256)));
    const auto stage = [&](const std::string& name) {
        const ChildPaths child{t.root / name / "inputs", t.root / name / "outputs", {}};
        fs::create_directories(child.outputs);
        for (const auto& file : files)
            if (file.role != FileRole::View)
                put(child.inputs / fs::u8path(file.path), get(prepared.inputs.at(file.blob.sha256)));
        return child;
    };
    const auto first = stage("first");
    const auto next = stage("next");
    const Assignment offer{task, "node", 0, {}, false};
    Requirements checked;
    std::uint64_t window = 0;
    const auto launch = [&](const ChildPaths& child, const fs::path& resume = {}) {
        return training_args(fs::path(app::exe_path()), offer, child, files, probes, resume, "0", checked, window);
    };
    const auto check_flag = [&](const auto& argv, const ChildPaths& child) {
        const auto flag = std::find(argv.begin(), argv.end(), "--lpips_checkpoints");
        require(flag != argv.end() && flag + 1 != argv.end() &&
                fs::path(*(flag + 1)) == child.inputs / fs::u8path(reference) &&
                std::count(argv.begin(), argv.end(), "--lpips_checkpoints") == 1,
                "LPIPS path was not rebased to the current attempt");
    };
    check_flag(launch(first), first);
    const auto source = first.inputs / fs::u8path(entry->path);
    put(source, "bad! linear");
    rejects([&] { (void)launch(first); }, "LPIPS model input does not match");
    fs::remove(source);
    rejects([&] { (void)launch(first); }, "LPIPS model input does not match");
    put(source, "alex linear");
    entry->role = FileRole::Startup;
    rejects([&] { (void)launch(first); }, "undeclared LPIPS model input");
    entry->role = FileRole::Model;

    const auto startup_blob = startup->blob;
    const auto startup_path = first.inputs / fs::u8path(startup->path);
    const auto no_reference = config + '}';
    put(startup_path, no_reference);
    startup->blob = {spirula::sha256_file(startup_path), no_reference.size()};
    rejects([&] { (void)launch(first); }, "missing LPIPS model reference");
    startup->blob = startup_blob;
    put(startup_path, config_bytes);

    const auto native = first.outputs / "run";
    TrainConfig saved;
    saved.data = first.inputs.string();
    saved.output_dir_prefix = first.outputs.string();
    saved.output_dir_name = "run";
    saved.disable_viewer = saved.save_full_checkpoint = true;
    saved.num_iterations = 20;
    saved.cap_max = 1000;
    saved.init_ply = (first.inputs / "seed.ply").string();
    saved.eval_mode = "interval";
    const auto save_settings = [&](const std::string& path) {
        saved.lpips_checkpoints = path;
        std::string settings = R"({"preset":"3dgs")";
        for (const auto& [key, value] : train_config_json_pairs(saved)) settings += ',' + json_quote(key) + ':' + value;
        put(native / "config.json", settings + '}');
    };
    const double center[3]{};
    put(native / "scene_transform.json", spirula::scene_transform_json({}, "none", center));
    put(native / "run.json", R"({"status":"stopped","final_checkpoint":true,"final_step":7})");
    put(native / "run.ply", "ply\n");
    checkpoint(native / "run.tar");
    save_settings(models.string());
    rejects([&] { (void)training_outputs(native, Outcome::Stopped, t.hashes); }, "portable LPIPS model reference");
    save_settings((first.inputs / fs::u8path(reference)).string());
    const auto results = training_outputs(native, Outcome::Stopped, t.hashes);
    (void)training_outputs(native, Outcome::Stopped, t.hashes, true);
    const auto portable = get(native / "config.json");
    const auto portable_config = json_parse(portable);
    const auto* saved_lpips = portable_config.find("lpips_checkpoints");
    require(saved_lpips && saved_lpips->str == reference, "returned LPIPS path was not portable");
    (void)resumed_requirements(task.needs, files, probes, results, native / "config.json");
    check_flag(launch(next, native), next);
    fs::remove(next.inputs / fs::u8path(entry->path));
    rejects([&] { (void)launch(next, native); }, "LPIPS model input does not match");
    put(next.inputs / fs::u8path(entry->path), "alex linear");

    const auto with_reference = [&](const std::string& replacement) {
        auto changed = portable;
        changed.replace(changed.find(reference), reference.size(), replacement);
        put(native / "config.json", changed);
    };
    with_reference("unlisted-weights");
    rejects([&] { (void)training_outputs(native, Outcome::Stopped, t.hashes, true); }, "portable LPIPS model reference");
    with_reference(".spirula-cluster/lpips-" + std::string(64, 'a'));
    rejects([&] { (void)resumed_requirements(task.needs, files, probes, results, native / "config.json"); },
            "undeclared LPIPS model input");
    rejects([&] { (void)launch(next, native); }, "saved LPIPS models differ");

    put(models / "alex.pth", "changed alex linear");
    const auto changed = job(relative);
    require(changed.graph[0].task.manifest.sha256 != task.manifest.sha256 &&
            changed.inputs.count(spirula::sha256_file(models / "alex.pth")) == 1,
            "a changed override reused the previous model snapshot");
#endif
}
}  // namespace

int main() {
    try { test(); test_independent_resume(); test_split(); largest_merge(); test_lpips(); }
    catch (const std::exception& e) { std::cerr << e.what() << '\n'; return 1; }
    return 0;
}
