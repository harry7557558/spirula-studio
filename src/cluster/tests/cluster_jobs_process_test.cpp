#include "cluster/jobs/Jobs.h"

#include "app/gui/Subprocess.h"
#include "cluster/TrainControl.h"
#include "core/AtomicFile.h"
#include "core/FileLock.h"
#include "core/Sha256.h"

#include <chrono>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <future>
#include <iostream>
#include <stdexcept>
#include <thread>

using namespace spirula::cluster;
using namespace std::chrono_literals;
namespace fs = std::filesystem;

namespace {

void require(bool passed, const char* why) {
    if (!passed) throw std::runtime_error(why);
}
void put(const fs::path& path, std::string_view bytes = {}) {
    require(spirula::write_file_atomic(path, bytes.data(), bytes.size()), "fixture write failed");
}
std::string get(const fs::path& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("cannot read test mailbox: " + path.string());
    return {std::istreambuf_iterator<char>(in), {}};
}
void wait_file(const fs::path& path) {
    const auto deadline = std::chrono::steady_clock::now() + 8s;
    while (!fs::exists(path)) {
        if (std::chrono::steady_clock::now() >= deadline)
            throw std::runtime_error("fixture marker timeout: " + path.string());
        std::this_thread::sleep_for(5ms);
    }
}
Blob blob(std::string_view text) {
    spirula::Sha256 sha;
    sha.update(reinterpret_cast<const std::uint8_t*>(text.data()), text.size());
    return {sha.hex(), text.size()};
}

fs::path roaming(const fs::path& root, const std::string& id) { return root / id / "roaming"; }
fs::path local(const fs::path& root, const std::string& id) { return root / id / "local"; }
void environment(const char* name, const fs::path& path) {
    fs::create_directories(path);
#ifdef _WIN32
    require(_putenv_s(name, path.string().c_str()) == 0, "cannot isolate Windows profile");
#else
    require(setenv(name, path.c_str(), 1) == 0, "cannot isolate POSIX profile");
#endif
}
void profile(const fs::path& root, const std::string& id) {
    environment("APPDATA", roaming(root, id));
    environment("LOCALAPPDATA", local(root, id));
}

class Process {
public:
    explicit Process(std::vector<std::string> argv)
        : result_(std::async(std::launch::async, [this, argv = std::move(argv)] {
            return gui::run_process(argv, {}, [](const std::string& line) { std::cerr << line << '\n'; }, stop_);
        })) {}
    ~Process() { if (result_.valid()) { stop_.store(true); result_.wait(); } }
    void kill() { stop_.store(true); require(join() == gui::kCancelled, "fixture child was not killed"); }
    int join() {
        if (result_.wait_for(12s) != std::future_status::ready) {
            stop_.store(true);
            throw std::runtime_error("fixture child failed to exit");
        }
        return result_.get();
    }
private:
    std::atomic<bool> stop_{false};
    std::future<int> result_;
};

std::string input_manifest() {
    return encode_manifest({{"scenes/images/image.ppm", blob("P3\n1 1\n255\n0 0 0\n"), 0, FileRole::View},
                            {"scenes/project.json", blob("{}"), 0, FileRole::Startup}});
}
TaskNode node_task(std::string task, std::vector<std::string> deps = {}) {
    return {{{"process", std::move(task), 1}, TaskKind::Train, blob(input_manifest()), std::nullopt,
             {256, 128, 0, 1, false}, json_parse(R"({"train_config":"scenes/project.json"})")},
            std::move(deps), 1};
}
NodeResources resources(std::string id) {
    return {std::move(id), {TaskKind::Train}, 4096, 2048, 1, {}, 1, 100, 0, {}};
}

fs::path output(const fs::path& root, const std::string& id, const Attempt& attempt) {
    return attempt_directory(local(root, id) / "attempts", attempt) / "outputs";
}

int fake_child(const fs::path& root, const fs::path& folder, const std::string& id, std::string_view mode) {
    TrainControl control;
    require(static_cast<bool>(control), "fake trainer did not inherit stop pipe");
    require(fs::path(std::getenv("APPDATA")) == roaming(root, id) && fs::path(std::getenv("LOCALAPPDATA")) == local(root, id),
            "fake trainer did not inherit isolated profile");
    spirula::FileLock lifetime(folder / "trainer.lock");
    put(folder / "child-ready");
    if (mode == "work-error") return 1;
    if (mode == "crash") {
#ifdef _WIN32
        TerminateProcess(GetCurrentProcess(), static_cast<UINT>(0xc0000005u));
#else
        std::raise(SIGKILL);
#endif
        return 99;
    }
    if (mode == "complete") { put(folder / "result.bin", "verified fake result\n"); return 0; }
    const auto until = std::chrono::steady_clock::now() + 12s;
    bool read = false;
    while (std::chrono::steady_clock::now() < until) {
        if (!read && control.take_stop()) {
            read = true;
            put(folder / "stop-read");
            if (mode == "stop") {
                put(folder / "checkpoint.ckpt", "fake checkpoint\n");
                put(folder / "config.json", "{}\n");
                return 130;
            }
        }
        std::this_thread::sleep_for(5ms);
    }
    return 98;
}

ChildExit execute(const std::string& exe, const fs::path& root, const std::string& id, const TaskSpec& spec,
                  const fs::path& attempts, const std::string& mode) {
    const auto attempt = attempt_directory(attempts, spec.attempt);
    fs::create_directories(attempt);
    const auto folder = attempt / "outputs";
    std::atomic<bool> stop{false};
    const JobTime epoch{};
    const std::optional<JobTime> deadline = mode == "stubborn" ? std::optional<JobTime>(epoch + 5s) : std::nullopt;
    return run_task_child(spec, input_manifest(), attempt, [&](const TaskSpec&, const ChildPaths& paths) {
        require(paths.outputs == folder && paths.input("scenes", "images/image.ppm") ==
                paths.inputs / "scenes" / "images" / "image.ppm", "child paths not rebased to attempt");
        // The caller's parser supplies embedded references.
        bool refused = false;
        try { paths.input("scenes", "../unlisted"); }
        catch (const std::exception&) { refused = true; }
        require(refused, "embedded traversal reached the child");
        if (mode == "non-native") {
            const auto script = paths.outputs / "shell-script.cmd";
#ifdef _WIN32
            put(script, "@echo ran > shell-ran\r\n");
#else
            put(script, "printf ran > shell-ran\n");
            fs::permissions(script, fs::perms::owner_exec, fs::perm_options::add);
#endif
            return std::vector<std::string>{script.string()};
        }
        return std::vector<std::string>{exe, "fake", root.string(), paths.outputs.string(), id, mode};
    }, stop, [&] {
        if (mode == "stop" && fs::exists(folder / "child-ready")) stop.store(true);
        if (mode != "stubborn") return epoch;
        if (fs::exists(folder / "stop-read")) return epoch + 5s + kStopGrace;
        return fs::exists(folder / "child-ready") ? epoch + 5s : epoch;
    }, deadline);
}

void node_process(const std::string& exe, const fs::path& root, const std::string& id) {
    profile(root, id);
    const auto spec = decode_task(get(root / (id + ".offer")));
    const auto folder = output(root, id, spec.attempt);
    const auto rc = execute(exe, root, id, spec, local(root, id) / "attempts", id == "node-a" ? "hold" : "complete");
    require(rc.outcome == Outcome::Completed && rc.exit_code == 0, "fake node did not complete work");
    const auto mf = encode_manifest({{"result.bin", blob(get(folder / "result.bin")), 0, FileRole::Result}});
    put(root / (id + ".manifest"), mf);
    put(root / (id + ".result"), encode_result({spec.attempt, rc.outcome, blob(mf), ""}));
    wait_file(root / (id + ".ack"));
    if (id != "node-c") return;
    for (const auto& mode : {"work-error", "crash", "stop", "stubborn", "non-native"}) {
        const std::string_view kind = mode;
        const auto attempts = local(root, id) / mode;
        const auto test = execute(exe, root, id, spec, attempts, mode);
        const auto results = attempt_directory(attempts, spec.attempt) / "outputs";
        if (kind == "work-error") require(test.outcome == Outcome::WorkError && test.exit_code == 1, "work error misclassified");
        else if (kind == "crash") require(test.outcome == Outcome::InfrastructureError && test.exit_code < 0, "child crash misclassified");
        else if (kind == "stop") require(test.outcome == Outcome::Stopped && test.exit_code == 130 &&
                                         fs::exists(results / "checkpoint.ckpt"), "clean stop did not save or was misclassified");
        else if (kind == "stubborn")
            require(test.outcome == Outcome::InfrastructureError && test.exit_code == gui::kCancelled &&
                    fs::exists(results / "stop-read"), "controlled deadline/grace did not stop then kill a stubborn child");
        else require(test.outcome == Outcome::InfrastructureError && test.exit_code == gui::kSpawnFailed &&
                     !fs::exists(results / "shell-ran"), "non-native callback executable ran through a shell");
    }
}

TaskResult result(const fs::path& root, const std::string& id) {
    wait_file(root / (id + ".result"));
    return decode_result(get(root / (id + ".result")));
}
VerifiedResult prepare(JobScheduler& jobs, Store& store, const fs::path& root, const std::string& id, const TaskResult& res) {
    const auto mf = get(root / (id + ".manifest"));
    const auto out = get(output(root, id, res.attempt) / "result.bin");
    return jobs.prepare_result(id, res, store, [&](const Blob& wanted, std::uint64_t offset, void* dest, std::size_t bytes) {
        const auto chunk = std::string_view(wanted.sha256 == res.manifest->sha256 ? mf : out)
            .substr(static_cast<std::size_t>(offset), bytes);
        std::memcpy(dest, chunk.data(), chunk.size());
        return chunk.size();
    });
}

void hold_for_crash(const fs::path& root, const char* marker) {
    put(root / marker);
    // Only the test can terminate this coordinator at the chosen production API boundary.
    wait_file(root / "unexpected-coordinator-release");
}

void coordinator_process(const fs::path& root, std::string_view phase) {
    profile(root, "coordinator");
    const auto persisted = fs::path(std::getenv("APPDATA"));
    const auto now = JobTime{} + (phase == "seed" ? kAttemptTimeout * 0 : kAttemptTimeout * 4);
    JobScheduler jobs(persisted, now);
    Store store(fs::path(std::getenv("LOCALAPPDATA")) / "transfer", 1'000'000);
    if (phase == "seed") {
        jobs.add_job({node_task("primary"), node_task("dependent", {"primary"})});
        const auto first = jobs.dispatch(now, {resources("node-a")});
        require(first.size() == 1 && first[0].task.attempt.number == 1, "first real node was not assigned");
        put(root / "node-a.offer", encode_task(first[0].task));
        wait_file(root / "node-a.killed");
        const auto next = jobs.dispatch(now + kAttemptTimeout, {resources("node-a"), resources("node-b")});
        require(next.size() == 1 && next[0].node == "node-b" && next[0].task.attempt.number == 2,
                "killed node was not replaced after the deadline");
        put(root / "node-b.offer", encode_task(next[0].task));
        const auto completed = result(root, "node-b");
        const auto checked = prepare(jobs, store, root, "node-b", completed);
        (void)checked;
        hold_for_crash(root, "before-publish");
        return;
    }
    const auto b = result(root, "node-b");
    if (phase == "publish") {
        require(jobs.status("process", "primary")->phase == TaskPhase::Active &&
                jobs.dispatch(now + kAttemptTimeout - 1s, {resources("node-c")}).empty(),
                "pre-publish death falsely completed work or skipped restart grace");
        require(jobs.reconnect("node-b", b.attempt, now + kAttemptTimeout - 1s) == Reconnect::Continue,
                "surviving node did not regain its lease");
        require(jobs.publish_result(prepare(jobs, store, root, "node-b", b)) == Receipt::Published,
                "surviving node did not publish its verified result");
        hold_for_crash(root, "after-publish");
        return;
    }
    require(jobs.status("process", "primary")->phase == TaskPhase::Completed &&
            jobs.reconnect("node-b", b.attempt, now) == Reconnect::Finished &&
            jobs.publish_result(jobs.prepare_result("node-b", b, store, {})) == Receipt::AlreadyPublished,
            "post-publish crash/lost ACK did not recover idempotently without fetch");
    auto late = b;
    late.attempt.number = 1;
    require(jobs.reconnect("node-a", late.attempt, now) == Reconnect::Stop &&
            jobs.publish_result(jobs.prepare_result("node-a", late, store, {})) == Receipt::Stale,
            "late node could change the committed result");
    const auto directory = persisted / "jobs" / "results";
    unsigned receipts = 0;
    for (unsigned i = 1; i <= kMaxAttempts; ++i) {
        auto a = b.attempt; a.number = i;
        if (fs::exists(attempt_directory(directory, a) / "result.json")) ++receipts;
    }
    require(receipts == 1, "coordinator restart published primary task more than once");
    put(root / "node-b.ack");
    const auto offers = jobs.dispatch(now, {resources("node-c")});
    require(offers.size() == 1 && offers[0].node == "node-c" && offers[0].task.attempt.task == "dependent",
            "durable completion did not release dependent task");
    put(root / "node-c.offer", encode_task(offers[0].task));
    const auto c = result(root, "node-c");
    require(jobs.publish_result(prepare(jobs, store, root, "node-c", c)) == Receipt::Published,
            "third isolated node could not publish");
    put(root / "node-c.ack");
}

struct Fixture {
    fs::path path = spirula::reserve_file_directory(fs::temp_directory_path() / "spirula-cluster-jobs-process");
    ~Fixture() { std::error_code ignored; fs::remove_all(path, ignored); }
};

void orchestrate(const std::string& exe, const fs::path& root) {
    Process first({exe, "coordinator", root.string(), "seed"});
    wait_file(root / "node-a.offer");
    Process a({exe, "node", root.string(), "node-a"});
    const auto attempt = decode_task(get(root / "node-a.offer")).attempt;
    const auto folder = output(root, "node-a", attempt);
    wait_file(folder / "child-ready");
    a.kill();
    { spirula::FileLock child_gone(folder / "trainer.lock"); }
    put(root / "node-a.killed");
    wait_file(root / "node-b.offer");
    Process b({exe, "node", root.string(), "node-b"});
    wait_file(root / "before-publish");
    first.kill();
    Process second({exe, "coordinator", root.string(), "publish"});
    wait_file(root / "after-publish");
    second.kill();
    Process third({exe, "coordinator", root.string(), "recover"});
    wait_file(root / "node-c.offer");
    Process c({exe, "node", root.string(), "node-c"});
    require(third.join() == 0 && b.join() == 0 && c.join() == 0, "fixture child reported failure");
}

} // namespace

int main(int argc, char** argv) {
    try {
        const auto exe = fs::absolute(argv[0]).string();
        if (argc == 6 && std::string_view(argv[1]) == "fake") return fake_child(argv[2], argv[3], argv[4], argv[5]);
        if (argc == 4 && std::string_view(argv[1]) == "node") node_process(exe, argv[2], argv[3]);
        else if (argc == 4 && std::string_view(argv[1]) == "coordinator") coordinator_process(argv[2], argv[3]);
        else {
            require(argc == 1, "invalid fixture invocation");
            Fixture fixture;
            orchestrate(exe, fixture.path);
            std::cout << "jobs T1: three profiles, mid-task kill, two publish-boundary kills, lost ACK, late duplicate, child stop and timeouts\n";
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
