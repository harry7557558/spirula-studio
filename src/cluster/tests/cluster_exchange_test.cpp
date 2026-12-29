#include "cluster/exchange/Records.h"
#include "core/Sha256.h"

#include <condition_variable>
#include <cstdio>
#include <fstream>
#include <future>
#include <mutex>
#include <thread>

namespace {
using namespace std::chrono_literals;
using namespace spirula::cluster;
namespace fs = std::filesystem;

const net::Settings host_name{"Exchange host", "exchange-test"};
const net::Settings node_name{"Exchange \xC3\xA9", host_name.revision};
constexpr auto kWait = 12s;
constexpr std::uint64_t kDiskLimit = (UINT64_C(1) << 56) + 123;

void check(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

struct Temp {
    fs::path root = fs::temp_directory_path() / ("spirula-exchange-test-" + net::random_token());
    Temp() { fs::create_directories(root); }
    ~Temp() { std::error_code ignored; fs::remove_all(root, ignored); }
};

Blob write_blob(const fs::path& path, std::string_view data) {
    std::ofstream stream(path, std::ios::binary);
    stream.write(data.data(), static_cast<std::streamsize>(data.size()));
    stream.close();
    check(static_cast<bool>(stream), "cannot create test blob");
    spirula::Sha256 hash;
    hash.update(reinterpret_cast<const std::uint8_t*>(data.data()), data.size());
    return {hash.hex(), data.size()};
}

bool equal(const Attempt& a, const Attempt& b) {
    return a.job == b.job && a.task == b.task && a.number == b.number;
}

std::string read_blob(const Fetch& fetch, const Blob& blob) {
    std::string data(static_cast<std::size_t>(blob.size), '\0');
    std::size_t offset = 0;
    while (offset < data.size()) {
        const auto bytes = std::min(kChunkBytes, data.size() - offset);
        const auto n = fetch(blob, offset, data.data() + offset, bytes);
        check(n && n <= bytes, "cluster fetch broke a declared range");
        offset += n;
    }
    return data;
}

struct Scenario {
    explicit Scenario(const fs::path& root, bool drop_link)
        : remote(drop_link), input_data(std::string(kChunkBytes, 'i') + "input tail"),
          output_data(std::string(kChunkBytes, 'o') + "output tail"),
          input_blob(write_blob(root / "input", input_data)), output_blob(write_blob(root / "output", output_data)),
          manifest(write_blob(root / "result", encode_manifest({{"result.bin", output_blob, 0, FileRole::Result}}))),
          input_files{{input_blob.sha256, root / "input"}},
          output_files{{output_blob.sha256, root / "output"}, {manifest.sha256, root / "result"}},
          allow_tail(!remote), allow_receipt(!remote) {}

    const bool remote;
    const std::string input_data, output_data;
    const Blob input_blob, output_blob, manifest;
    const BlobFiles input_files, output_files;
    const Attempt work{"example", "work", 1}, stop{"example", "cancel", 2};
    std::mutex mutex;
    std::condition_variable cv;
    bool allow_tail, allow_receipt;
    bool progress_seen = false, tail_requested = false, want_stop = false, committed = false, stopped = false;
    unsigned started = 0, stopped_starts = 0, publishes = 0, replays = 0, released = 0, clears = 0, controls = 0;
    bool stopped_released = false, paused_seen = false;

    template<class Predicate>
    void until(Predicate predicate, const char* because) {
        std::unique_lock<std::mutex> lock(mutex);
        check(cv.wait_for(lock, kWait, predicate), because);
    }

    template<class Change>
    void set(Change change) {
        const std::lock_guard<std::mutex> lock(mutex);
        change();
        cv.notify_all();
    }

    Assignment offer(const Attempt& a) const {
        TaskSpec task{a, TaskKind::Benchmark, input_blob, {}, {}, json_parse(R"({"capability":"train"})")};
        return {std::move(task), node_name.name, {}, {}, false};
    }

    HostHooks host() {
        return {
            [this](const Inventory& inv) {
                check(inv.resources.id == node_name.name && inv.resources.disk_bytes == kDiskLimit + 1,
                    "inventory identity or exact quantities changed");
                const std::lock_guard<std::mutex> lock(mutex);
                Commands commands;
                commands.limits.disk_bytes = kDiskLimit;
                commands.clear_cache = 41;
                if (!committed) commands.offers.push_back(offer(work)); // Replay an unacknowledged offer.
                for (const auto& a : inv.active) {
                    if (equal(a.attempt, work) && a.progress == "loaded first chunk") progress_seen = true;
                    if (equal(a.attempt, stop) && a.progress == "ready to stop") commands.stop.push_back(stop);
                }
                if (want_stop && !stopped && commands.stop.empty()) commands.offers.push_back(offer(stop));
                if (stopped) commands.paused = true;
                cv.notify_all();
                return commands;
            },
            [this](const Attempt& a) {
                check(equal(a, work) || equal(a, stop), "input authorized for wrong attempt");
                return file_fetch(input_files);
            },
            [this](const TaskResult& r, const Fetch& fetch) {
                if (equal(r.attempt, stop)) {
                    check(r.outcome == Outcome::Stopped, "cancelled task did not report stopped");
                    set([&] { stopped = true; });
                    return Receipt::Published;
                }
                check(equal(r.attempt, work) && r.outcome == Outcome::Completed && r.manifest.has_value(),
                    "unexpected completed result");
                {
                    const std::lock_guard<std::mutex> lock(mutex);
                    if (committed) {
                        ++replays;
                        cv.notify_all();
                        return Receipt::AlreadyPublished;
                    }
                }
                const auto entries = decode_manifest(read_blob(fetch, *r.manifest));
                check(entries.size() == 1 && entries.front().path == "result.bin", "result manifest changed");
                check(read_blob(fetch, entries.front().blob) == output_data, "reverse transfer corrupted output");
                set([&] { committed = true; ++publishes; });
                until([&] { return allow_receipt; }, "test did not release receipt");
                return Receipt::Published;
            }
        };
    }

    WorkerHooks worker() {
        return {
            [] {
                Inventory inv;
                inv.resources.id = node_name.name;
                inv.resources.capabilities = {TaskKind::Benchmark};
                inv.resources.disk_bytes = kDiskLimit + 1;
                inv.resources.cores = 4;
                return inv;
            },
            [this](const Limits& limits, bool paused, std::uint64_t clear) {
                check(limits.disk_bytes == kDiskLimit, "control did not preserve uint64 disk limit");
                check(!clear || clear == 41, "clear request ID changed");
                set([&] {
                    if (clear) ++clears;
                    ++controls;
                    if (paused) {
                        check(stopped, "pause arrived before it was requested");
                        paused_seen = true;
                    }
                });
            },
            [this](const Assignment& a, const Fetch& fetch, const std::atomic_bool& cancelled, const Progress& progress) {
                if (equal(a.task.attempt, stop)) {
                    set([&] { ++stopped_starts; });
                    progress("ready to stop");
                    const auto end = std::chrono::steady_clock::now() + kWait;
                    while (!cancelled.load() && std::chrono::steady_clock::now() < end) std::this_thread::sleep_for(10ms);
                    check(cancelled.load(), "Stop did not reach worker hook");
                    std::string last_input(input_data.size() - kChunkBytes, '\0');
                    check(fetch(input_blob, kChunkBytes, last_input.data(), last_input.size()) == last_input.size() &&
                        last_input == std::string_view(input_data).substr(kChunkBytes),
                        "graceful stop interrupted the final step's uncached input");
                    std::shared_ptr<const void> hold(nullptr, [this](const void*) { set([&] { stopped_released = true; }); });
                    return Produced{{a.task.attempt, Outcome::Stopped, {}, "stopped"}, {}, std::move(hold)};
                }
                check(equal(a.task.attempt, work), "unexpected task ran");
                set([&] { ++started; });
                char denied = '\0';
                check(fetch(output_blob, 0, &denied, 1) == 0, "fetched a blob outside the attempt allowlist");
                std::string first(kChunkBytes, '\0');
                check(fetch(input_blob, 0, first.data(), first.size()) == first.size(), "first input chunk did not arrive");
                progress("loaded first chunk");
                until([&] { return allow_tail; }, "test did not release next input range");
                std::string tail(input_data.size() - first.size(), '\0');
                set([&] { tail_requested = true; });
                check(fetch(input_blob, first.size(), tail.data(), tail.size()) == tail.size() && first + tail == input_data,
                    "forward transfer corrupted input or did not resume");
                std::shared_ptr<const void> hold(nullptr, [this](const void*) { set([&] { ++released; }); });
                return Produced{{a.task.attempt, Outcome::Completed, manifest, "done"}, output_files, std::move(hold)};
            }
        };
    }

    void finish() {
        until([&] { return released == 1; }, "result files held after receipt");
        set([&] { want_stop = true; });
        until([&] { return stopped_released && paused_seen; }, "missing cancellation receipt or pause control");
        const std::lock_guard<std::mutex> lock(mutex);
        check(started == 1 && publishes == 1 && stopped_starts == 1 && clears == 1 && controls >= 2,
            "attempt, result or control duplicated, or inventory did not repeat");
        check(replays == (remote ? 1u : 0u), "lost receipt did not replay exactly once");
    }
};

struct Connection {
    std::atomic_bool done{false};
    std::unique_ptr<net::Channel> client, server;
    std::future<void> host_side, worker_side;

    Connection(net::Listener& listener, const std::shared_ptr<net::Profile>& profile,
               const HostHooks& host, Worker& worker, std::string_view code)
        : client(net::dial(profile, node_name, listener.endpoint(), host_name.name, code)), server(listener.accept(5s)) {
        check(static_cast<bool>(server), "authenticated loopback channel not accepted");
        host_side = std::async(std::launch::async, [&host, this] { serve_peer(*server, host, done); });
        try {
            worker_side = std::async(std::launch::async, [&worker, this] { worker.connect(*client, done); });
        } catch (...) {
            done.store(true);
            throw;
        }
    }
    ~Connection() { done.store(true); }

    static void lost(std::future<void>& side) {
        check(side.wait_for(kWait) == std::future_status::ready, "exchange ignored transport loss");
        try { side.get(); } catch (const std::runtime_error&) { return; }
        throw std::runtime_error("exchange returned normally on transport loss");
    }

    void quit() {
        done.store(true);
        host_side.get();
        worker_side.get();
    }
};

void inventory_codec() {
    using namespace exchange_detail;
    Inventory inv;
    inv.resources.id = node_name.name;
    inv.resources.cores = 4;
    inv.resources.gpu_vram = {0, 4096};
    const auto minimal = decode_inventory(encode_inventory(inv), node_name.name);
    check(minimal.resources.gpu_vram == inv.resources.gpu_vram &&
          minimal.cpu_name.empty() && !minimal.total_cores && !minimal.total_ram && !minimal.total_disk &&
          minimal.gpu_uuids.empty() && minimal.gpu_drivers.empty() && minimal.gpu_totals.empty() &&
          minimal.cached.empty(), "minimal inventory acquired hardware metadata");

    inv.cpu_name = "CPU \xC3\xA9";
    inv.total_cores = 16;
    inv.total_ram = kDiskLimit + 2;
    inv.total_disk = kDiskLimit + 3;
    inv.gpu_names = {"disabled GPU", "enabled GPU"};
    inv.gpu_uuids = {"", "uuid:00000000000000000000000000000001"};
    inv.gpu_drivers = {"first driver", "second driver"};
    inv.gpu_totals = {kDiskLimit + 4, kDiskLimit + 5};
    inv.cached = {kDiskLimit + 6, UINT64_MAX};
    const auto wire = encode_inventory(inv);
    const auto actual = decode_inventory(wire, node_name.name);
    check(actual.cpu_name == inv.cpu_name && actual.total_cores == inv.total_cores &&
          actual.total_ram == inv.total_ram && actual.total_disk == inv.total_disk &&
          actual.resources.gpu_vram == inv.resources.gpu_vram && actual.gpu_names == inv.gpu_names &&
          actual.gpu_uuids == inv.gpu_uuids && actual.gpu_drivers == inv.gpu_drivers &&
          actual.gpu_totals == inv.gpu_totals && actual.cached == inv.cached,
          "inventory codec changed hardware, GPU ordinals or cache fingerprints");

    const auto reject = [&](std::string_view bytes, const char* message) {
        try { decode_inventory(bytes, node_name.name); }
        catch (const std::runtime_error&) { return; }
        throw std::runtime_error(message);
    };
    reject(std::string_view(wire).substr(0, wire.size() - 1), "truncated fingerprint reached inventory");
    inv.gpu_uuids.erase(inv.gpu_uuids.begin());
    reject(encode_inventory(inv), "partial UUID array could shift GPU ordinals");
    inv.gpu_uuids.clear();
    inv.gpu_drivers[0] = "bad\ndriver";
    reject(encode_inventory(inv), "accepted control bytes in a GPU driver");
    inv.gpu_drivers.clear();
    inv.gpu_totals[1] = inv.resources.gpu_vram[1] - 1;
    reject(encode_inventory(inv), "accepted headroom above total VRAM");
    inv.gpu_totals.clear();
    inv.cached.resize(4097);
    reject(encode_inventory(inv), "accepted more than 4096 cache fingerprints");
}

void rejects_records(net::Listener& listener, const std::shared_ptr<net::Profile>& profile, const Scenario& s) {
    using namespace exchange_detail;
    for (unsigned which = 0; which < 3; ++which) {
        auto client = net::dial(profile, node_name, listener.endpoint(), host_name.name);
        auto server = listener.accept(5s);
        check(static_cast<bool>(server), "negative exchange connection not accepted");
        unsigned admissions = 0, reads = 0;
        const HostHooks hooks{
            [&](const Inventory&) { ++admissions; return Commands{}; },
            [&](const Attempt&) { ++reads; return Fetch{}; },
            {}
        };
        const std::atomic_bool quit{false};
        auto serving = std::async(std::launch::async, [&] { serve_peer(*server, hooks, quit); });
        Inventory inv;
        inv.resources.id = which == 0 ? "different authenticated node" : node_name.name;
        inv.active.push_back({s.work, {}});
        client->send({MessageType::Inventory, 1, encode_inventory(inv)});
        if (which != 0) {
            const auto controls = client->receive(2s);
            const auto end = client->receive(2s);
            check(controls && controls->type == MessageType::Limits && end && end->type == MessageType::Heartbeat,
                "valid inventory did not reach host");
            const Range range{which == 1 ? s.stop : s.work, s.input_blob, 0, which == 1 ? 1 : kChunkBytes + 1};
            client->send({MessageType::Fetch, 2, encode_range(range)});
        }
        check(serving.wait_for(2s) == std::future_status::ready, "malformed exchange record did not close peer");
        const char* expected[] = {"authenticated peer", "unannounced attempt", "out of bounds"};
        bool rejected = false;
        try { serving.get(); }
        catch (const std::runtime_error& e) { rejected = std::string_view(e.what()).find(expected[which]) != std::string_view::npos; }
        check(rejected && admissions == (which != 0 ? 1u : 0u) && reads == 0,
            "invalid node, attempt or range reached host hooks");
    }
}

void remote(const fs::path& root) {
    fs::create_directories(root);
    Scenario s(root, true);
    const auto host = s.host();
    Worker worker(s.worker());
    auto host_profile = std::make_shared<net::Profile>(root / "host");
    auto worker_profile = std::make_shared<net::Profile>(root / "worker");
    net::Listener listener(host_profile, host_name, {"127.0.0.1", 0});
    {
        Connection first(listener, worker_profile, host, worker, listener.issue_code());
        s.until([&] { return s.progress_seen; }, "typed progress did not reach coordinator");
        first.server->disconnect();
        Connection::lost(first.worker_side);
        Connection::lost(first.host_side);
    }
    s.set([&] { s.allow_tail = true; });
    s.until([&] { return s.tail_requested; }, "task did not continue while disconnected");
    {
        Connection second(listener, worker_profile, host, worker, {});
        s.until([&] { return s.committed; }, "result not committed after reconnect");
        s.set([&] { check(s.released == 0, "result files released before receipt"); });
        second.server->disconnect();
        Connection::lost(second.worker_side);
        s.set([&] { s.allow_receipt = true; });
        Connection::lost(second.host_side);
    }
    {
        Connection third(listener, worker_profile, host, worker, {});
        s.finish();
        third.quit();
    }
    rejects_records(listener, worker_profile, s);
}

void local(const fs::path& root) {
    fs::create_directories(root);
    Scenario s(root, false);
    const auto host = s.host();
    Worker worker(s.worker());
    std::atomic_bool quit{false};
    auto thread = std::async(std::launch::async, [&] { worker.local(host, quit); });
    try { s.finish(); }
    catch (...) { quit.store(true); throw; }
    quit.store(true);
    thread.get();
}
} // namespace

int main() {
    try {
        inventory_codec();
        const Temp temp;
        remote(temp.root / "remote");
        local(temp.root / "local");
        std::puts("PASS cluster exchange loopback, reconnect, cancelled task, receipt replay and local worker");
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "cluster_exchange_test: %s\n", e.what());
        return 1;
    }
}
