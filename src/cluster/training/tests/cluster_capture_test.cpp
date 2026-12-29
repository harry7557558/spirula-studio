#include "app/cluster/Coordinator.h"
#include "cluster/jobs/JobFiles.h"
#include "cluster/training/Capture.h"
#include "cluster/training/CaptureStages.h"
#include "core/AtomicFile.h"
#include "core/HashLedger.h"
#include "data/JsonWrite.h"
#ifdef SS_TOOL_SFM
#include "sfm/Pipeline.h"
#include "sfm/core/Matches.h"
#include "sfm/feature/MatchPartition.h"
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <set>
#include <stdexcept>

namespace {
namespace fs = std::filesystem;
using namespace spirula::cluster;
using namespace spirula::cluster::jobs_detail;

struct Fixture {
    fs::path root = spirula::reserve_file_directory(fs::temp_directory_path() / "cluster-capture");
    ~Fixture() { std::error_code ec; fs::remove_all(root, ec); }
};

void check(bool ok, const char* reason) {
    if (!ok) throw std::runtime_error(reason);
}

std::string fetch_bytes(const Fetch& fetch, const Blob& blob) {
    std::string bytes(blob.size, '\0');
    check(fetch(blob, 0, bytes.data(), bytes.size()) == bytes.size(), "incomplete stage input");
    return bytes;
}

void prepared_frames() {
#ifdef SS_TOOL_SFM
    Fixture t;
    const auto root = t.root / "prepared";
    const auto work = t.root / "staging";
    fs::create_directories(work);
    fs::create_directories(root / "sensors");
    fs::create_directories(root / "masks/left");
    for (const auto* folder : {"left", "right"}) {
        const auto dir = root / "images" / folder;
        fs::create_directories(dir);
        atomic_text(dir / "frame.ppm", "P6\n2 1\n255\nabcdef");
    }
    atomic_text(root / "masks/left/frame.png", "P5\n2 1\n255\nxy");
    atomic_text(root / "sensors/poses.csv", "1,2,3\n");
    atomic_text(root / "sensors/unrelated.csv", "4,5,6\n");
    atomic_text(work / "native.json", "{}");
    const auto manifest = root / "capture.json";
    const auto capture = [](std::string track) {
        return R"({"captures":[{"prefix":"left","track":")" + track + R"("}]})";
    };
    atomic_text(manifest, capture("sensors/poses.csv"));
    PreparedJob job;
    spirula::HashLedger hashes(t.root / "hashes");
    const auto options = json_parse(R"({"mask_features":true,"pieces":2})");
    prepare_capture(job, options, "capture", root, work, hashes);
    for (const auto& node : job.graph) {
        const auto& task = node.task;
        const auto files = decode_manifest(read_small(job.inputs.at(task.manifest.sha256), 8192));
        std::set<std::string> sent;
        for (const auto& f : files) sent.insert(f.path);
        if (task.kind == TaskKind::Extract) {
            check(sent.count("masks/left/frame.png") == sent.count("images/left/frame.ppm"),
                  "mask leaked to same-stem photo on another camera");
            check(!sent.count("capture.json") && !sent.count("sensors/poses.csv"), "feature shard received telemetry");
        } else {
            check(sent.count("capture.json") && sent.count("sensors/poses.csv") && !sent.count("sensors/unrelated.csv"),
                  "reconstruction lost the referenced track or sent unrelated data");
        }
    }
    atomic_text(manifest, capture("sensors/../../outside"));
    try { prepare_capture(job, options, "escape", root, work, hashes); }
    catch (const std::invalid_argument&) { return; }
    throw std::runtime_error("accepted a sensor track outside the prepared workspace");
#endif
}

void video_selection() {
    Fixture t;
    const auto root = t.root / "capture";
    fs::create_directories(root / "clips");
    fs::create_directories(root / "images");
    atomic_text(root / "clips/take.avi", "selected clip");
    atomic_text(root / "sibling.jpg", "unselected sibling");
    atomic_text(root / "images/other.ppm", "P6\n2 1\n255\nabcdef");
    const auto model = t.root / "chosen.ggml";
    atomic_text(model, "local weights");
    const auto settings = R"({"clips":[{"path":"clips/take.avi","skip":15,"keep":3}],"masks":{"text":"cat","model":)" +
                          json_quote(model.u8string()) + "}}";
    PreparedJob job;
    spirula::HashLedger hashes(t.root / "hashes");
    const auto capture = prepare_capture(job, json_parse(settings), "clip", root, t.root, hashes);
    check(capture.files.empty() && job.graph.front().task.kind == TaskKind::Mask, "clip-only capture included photos");
    for (const auto& [digest, path] : job.inputs)
        check(path.filename() != "sibling.jpg" && path.filename() != "other.ppm", "indexed an unselected photo");
    const auto clip = stage_options(t.root / "clip-0.json");
    check(clip.find("skip")->as_int() == 15 && clip.find("keep")->as_int() == 3, "lost native frame selection");
}

void partial_registration() {
    Fixture t;
    const auto root = t.root / "capture";
    fs::create_directories(root);
    const auto model = t.root / "chosen.bin";
    atomic_text(model, "weights");
    auto map = std::make_shared<Product>();
    map->kind = TaskKind::Map;
    for (int i = 0; i < 8; ++i) {
        const auto name = std::to_string(i) + ".ppm";
        atomic_text(root / name, "P6\n2 1\n255\nabcdef");
        if (i != 2) map->registered.insert("images/" + name);
    }
    PreparedJob job;
    spirula::HashLedger hashes(t.root / "hashes");
    const auto settings = R"({"pieces":8,"geometry":{"model":)" + json_quote(model.u8string()) + "}}";
    prepare_capture(job, json_parse(settings), "partial", root, t.root, hashes);
    std::set<std::string> selected;
    int omitted = 0;
    for (const auto& node : job.graph) {
        if (node.task.kind != TaskKind::Geometry) continue;
        const auto ready = bind_capture(node.task, job.inputs, t.root, {map});
        if (!ready) { ++omitted; continue; }
        const auto options = stage_options(t.root / ("ready-" + node.task.attempt.task) / "stage.json");
        const auto& photos = options.find("photos")->arr;
        check(photos.size() == 1 && selected.insert("images/" + photos.front().str).second,
              "empty or repeated geometry assignment");
    }
    check(omitted == 1 && selected == map->registered, "geometry did not follow registered cameras");
}

void measured_cameras() {
#ifdef SS_TOOL_SFM
    Fixture t;
    const auto source = t.root / "input";
    const auto output = t.root / "output";
    fs::create_directories(output);
    fs::create_directories(source / "images");
    fs::create_directories(source / "features");
    sfm::MatchesDatabase db;
    for (const std::string name : {"left", "right"}) {
        atomic_text(source / "images" / (name + ".ppm"), "P6\n2 1\n255\nabcdef");
        sfm::FeatureSet f;
        f.width = 2;
        f.height = 1;
        sfm::writeFeatures((source / "features" / (name + ".bin")).string(), f);
        db.images.push_back({name, 0});
    }
    sfm::writeMatches((source / "matches.bin").string(), db);
    const auto settings = R"({"camera_model":"opencv","focal":500,"rigs":["left,right"],"sequences":["left,right"]})";
    atomic_text(source / "stage.json", settings);
    TaskSpec task{};
    task.kind = TaskKind::Map;
    task.settings = json_parse(R"({"stage_config":"stage.json"})");
    ChildPaths child{source, output, [&](std::string_view, std::string_view name) { return resolve_path(source, name); }};
    spirula::HashLedger hashes(t.root / "hashes");
    for (const bool manifest : {false, true}) {
        if (manifest) atomic_text(source / "capture.json", R"({"cameras":[{"prefix":"left","focal":500}]})");
        const auto inputs = build_manifest(source, hashes);
        const auto argv = sfm_stage_args("spirula", task, child, ManifestPaths(inputs), {}, json_parse(settings));
        const auto has = [&](const char* flag) { return std::find(argv.begin(), argv.end(), flag) != argv.end(); };
        check(!has("--camera-model") && !has("--focal") && has("--rig") && has("--sequence") &&
              has("--manifest") == manifest, "mapping overrides measured cameras or drops capture structure");
    }
#endif
}

#ifdef SS_TOOL_SFM
void match_files(const fs::path& root, bool sequential) {
    sfm::SfmConfig cfg;
    cfg.pairs = sequential ? "sequential" : "exhaustive";
    cfg.loop_closure = false;
    cfg.threads = 1;
    cfg.quiet = true;
    check(cfg.finalize(sfm::CMD_MATCH).empty(), "invalid matching settings");
    const auto run = [&](const sfm::MatchPartition& part, sfm::MatchesDatabase& db) {
        std::vector<sfm::FeatureSet> feats;
        sfm::MatchStats stats;
        const auto mode = sequential ? sfm::PairMode::Sequential : sfm::PairMode::Exhaustive;
        check(sfm::matchFeatureDir((root / "features").string(), cfg, mode, true, feats, db,
                                   stats, nullptr, nullptr, &part) == 0, "could not plan or join pairs");
    };
    sfm::MatchPartition plan;
    plan.plan = root / "pairs.plan";
    plan.count = 2;
    sfm::MatchesDatabase prepared;
    run(plan, prepared);

    // All candidates rejected. Sequential matching stays within folder a; b has one photo.
    const auto bytes = sfm::resume::recorded(plan.plan);
    const auto digest = bytes.substr(bytes.size() - 64);
    const auto parts = root / "parts";
    using Pairs = std::vector<sfm::match_parts::Pair>;
    sfm::match_parts::writeShard(parts / "0.part", digest, 0, sequential ? Pairs{{0, 1}, {0, 2}} : Pairs{{0, 1}}, {}, 0);
    sfm::match_parts::writeShard(parts / "1.part", digest, 1, sequential ? Pairs{{1, 2}} : Pairs{}, {}, 0);
    sfm::MatchPartition join;
    join.plan = plan.plan;
    join.join_dir = parts;
    sfm::MatchesDatabase joined;
    run(join, joined);
    sfm::writeMatches((root / "matches.bin").string(), joined);
}

double match_rate(const Coordinator& host) {
    const auto machines = host.machines();
    double speed = 0;
    for (const auto& rate : machines.at("worker").rates) {
        check(!rate.capability.empty(), "uncalibrated stage wrote an unnamed speed sample");
        if (rate.capability == "match") speed = rate.per_second;
    }
    return speed;
}
#endif

void test(bool sequential) {
    Fixture t;
    const auto input = t.root / "photos";
    for (const auto* name : {"a", "b"}) {
        fs::create_directories(input / name);
        atomic_text(input / name / "same.ppm", "P6\n2 1\n255\nabcdef");
    }
    if (sequential) {
        atomic_text(input / "a/1.ppm", "P6\n2 1\n255\nabcdef");
        atomic_text(input / "a/2.ppm", "P6\n2 1\n255\nabcdef");
    }
    Request run{};
    run.action = Action::Run;
    run.nodes = {"worker"};
    run.job_file = t.root / "job.json";
    spirula::HashLedger hashes(t.root / "hashes");
    const auto job = [&](const std::string& prepare, const std::string& runs) {
        atomic_text(run.job_file, "{\"dataset\":\"photos\",\"prepare\":" + prepare + ",\"runs\":" + runs + "}");
    };
    for (const auto* invalid : {R"({"pieces":0})", R"({"pieces":1,"extra":true})", R"({"clips":["../job.json"]})"}) {
        job(invalid, "[]");
        try { prepare_training(run.job_file, "job", t.root / "bad", hashes); }
        catch (const std::invalid_argument&) { continue; }
        throw std::runtime_error("accepted invalid dataset preparation");
    }
    const auto runs = R"([{"id":"fit","config":{"eval_lpips":false,"cap_max":1000}}])";
    job(R"({"pieces":2,"pairs":"exhaustive"})", runs);
    const auto graph = prepare_training(run.job_file, "job", t.root / "work", hashes).graph;
    const auto estimate = [&](const char* id) {
        for (const auto& node : graph) if (node.task.attempt.task == id) return node.work;
        throw std::runtime_error("missing match shard");
    };
    check(estimate("match-0") == (sequential ? 3 : 1) && estimate("match-1") == (sequential ? 3 : 0),
          "exhaustive preview did not divide the candidate pairs across shards");
    check(graph.back().task.kind == TaskKind::Train && graph.back().dependencies == std::vector<std::string>{"map"},
          "training can start before reconstruction");
    check(!graph[graph.size() - 2].task.needs.gpu && graph[graph.size() - 2].task.kind == TaskKind::Map,
          "the whole camera solve needs a CPU slot");
#ifdef SS_TOOL_SFM
    Store store(t.root / "cache", 1ULL << 30);
    const auto root = t.root / "host";
    Inventory worker;
    worker.resources = {"worker", {TaskKind::Extract, TaskKind::Match, TaskKind::Map, TaskKind::Train},
                        16ULL << 30, 16ULL << 30, 4, {8ULL << 30}};
    worker.gpu_names = {"test"};
    if (sequential) job(R"({"pieces":2,"pairs":"sequential"})", runs);
    const auto publish = [&](const HostHooks& node, const Attempt& a, const std::vector<std::string>& paths) {
        BlobFiles blobs;
        Manifest files;
        for (const auto& path : paths) {
            const auto file = t.root / fs::u8path(path);
            const Blob blob{hashes.get(file), fs::file_size(file)};
            blobs.emplace(blob.sha256, file);
            files.push_back({path, blob, 0, FileRole::Result});
        }
        const auto table = register_bytes(blobs, t.root / "manifest", encode_manifest(files));
        check(node.publish({a, Outcome::Completed, table, {}}, file_fetch(blobs)) == Receipt::Published,
              "could not publish preparation output");
    };
    std::set<std::string> names;
    {
        Coordinator host(root, store, "host", "test");
        const auto node = host.hooks("worker");
        node.update(worker);
        host.job(run);
        for (int i = 0; i < 2; ++i) {
            const auto commands = node.update(worker);
            check(commands.offers.size() == 1, "unexpected extraction concurrency");
            const auto& task = commands.offers.front().task;
            check(task.kind == TaskKind::Extract, "matching started before the last feature receipt");
            const auto fetch = node.source(task.attempt);
            const auto inputs = decode_manifest(fetch_bytes(fetch, task.manifest));
            check(inputs.size() == (sequential ? 3u : 2u), "a shard received photos from another piece");
            std::vector<std::string> outputs;
            for (const auto& f : inputs) if (f.path != "stage.json") {
                const auto name = f.path.substr(7);
                const auto path = t.root / "features" / fs::u8path(name).replace_extension(".bin");
                outputs.push_back(path.lexically_relative(t.root).generic_u8string());
                check(names.insert(outputs.back()).second, "same-basename photos collided");
                fs::create_directories(path.parent_path());
                sfm::FeatureSet features;
                features.width = 2;
                features.height = 1;
                sfm::writeFeatures(path.string(), features);
            }
            publish(node, task.attempt, outputs);
        }
    }
    run.action = Action::Status;
    fs::path occupied;
    {
        Coordinator host(root, store, "host", "test");
        const auto node = host.hooks("worker");
        const auto commands = node.update(worker);
        check(commands.offers.size() == 1, "lost pending match plan on restart");
        const auto& task = commands.offers.front().task;
        check(task.attempt.task == "plan-pairs", "restart reissued completed work");
        const auto fetch = node.source(task.attempt);
        const auto files = decode_manifest(fetch_bytes(fetch, task.manifest));
        std::set<std::string> seen;
        for (const auto& file : files) if (file.path != "stage.json") {
            check(fetch_bytes(fetch, file.blob).substr(0, 4) == "VKFT", "missing feature after restart");
            seen.insert(file.path);
        }
        check(seen == names && seen.count("features/a/same.bin") && seen.count("features/b/same.bin"),
              "restart lost one camera's features");
        occupied = t.root / "cluster-results" / task.attempt.job / "dataset";
        fs::create_directories(occupied);
        atomic_text(occupied / ".spirula-capture", "other dataset");
        match_files(t.root, sequential);
        publish(node, task.attempt, {"pairs.plan"});
        check(match_rate(host) == 0, "pair planning recorded a match rate");
    }

    // Restart with the exact ranges already bound, before either shard starts.
    Coordinator recovered(root, store, "host", "test");
    const auto node = recovered.hooks("worker");
    for (int i = 0; i < 4; ++i) {
        const auto work = node.update(worker);
        check(work.offers.size() == 1, "missing reconstruction task");
        const auto& stage = work.offers.front().task;
        const auto& id = stage.attempt.task;
        const auto before = match_rate(recovered);
        if (stage.kind == TaskKind::Map) {
            const std::vector<std::string> paths{"sparse/0/cameras.bin", "sparse/0/images.bin", "sparse/0/points3D.bin"};
            fs::create_directories(t.root / "sparse/0");
            for (const auto& path : paths) atomic_text(t.root / path, "result: " + path);
            publish(node, stage.attempt, paths);
            continue;
        }
        int pairs = 0;
        if (id == "join-pairs") {
            publish(node, stage.attempt, {"matches.bin"});
        } else {
            check(id == "match-0" || id == "match-1", "unexpected match task after replay");
            publish(node, stage.attempt, {id == "match-0" ? "parts/0.part" : "parts/1.part"});
            pairs = (sequential ? 2 : 1) - (id == "match-1" ? 1 : 0);
        }
        const auto after = match_rate(recovered);
        const auto status = recovered.job(run);
        const auto& tasks = status.find("tasks")->arr;
        const auto it = std::find_if(tasks.begin(), tasks.end(), [&](const auto& t) { return t.find("id")->str == id; });
        check(it != tasks.end() && !it->has("speed_warning"), "missing task or invalid match sample");
        if (!pairs)
            check(after == before, "empty shard or join changed the pair rate");
        else
            check(std::abs(after * it->get_double("seconds", 0) - pairs) < 1e-5,
                  "match speed was not measured in assigned pairs per second after replay");
    }
    const auto report = recovered.job(run);
    const auto& fit = report.find("tasks")->arr.back();
    check(fit.find("id")->str == "fit" && fit.find("phase")->str == "failed" &&
          fit.find("detail")->str.find("another dataset") != std::string::npos &&
          read_small(occupied / ".spirula-capture", 64) == "other dataset" && node.update(worker).offers.empty(),
          "publication failure overwrote the dataset or stranded a dependent training run");
#endif
}
}  // namespace

int main() {
    try {
        video_selection();
        partial_registration();
        measured_cameras();
        prepared_frames();
        test(false);
#ifdef SS_TOOL_SFM
        test(true);
#endif
    }
#ifdef SS_TOOL_SFM
    catch (const sfm::match_parts::Invalid& e) {
        std::fprintf(stderr, "Invalid match partition: %s\n", e.file.u8string().c_str());
        return 1;
    }
#endif
    catch (const std::exception& e) { std::fprintf(stderr, "%s\n", e.what()); return 1; }
    return 0;
}
