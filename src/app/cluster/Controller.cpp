#include "app/cluster/Application.h"
#include "app/cluster/Coordinator.h"
#include "app/cluster/Execution.h"
#include "app/cluster/Placement.h"
#include "app/cluster/Resources.h"
#include "app/AppPaths.h"
#include "cluster/LocalControl.h"
#include "cluster/jobs/JobFiles.h"
#include "data/JsonWrite.h"

#include <algorithm>
#include <array>
#include <future>
#include <mutex>
#include <set>
#include <thread>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace spirula::cluster {
namespace {
namespace fs = std::filesystem;
using namespace jobs_detail;
using namespace std::chrono_literals;

std::string hostname() {
    std::array<char, 256> buf{};
#ifdef _WIN32
    DWORD size = static_cast<DWORD>(buf.size());
    if (GetComputerNameA(buf.data(), &size)) return {buf.data(), size};
#else
    if (!gethostname(buf.data(), buf.size() - 1)) return buf.data();
#endif
    throw std::runtime_error("cannot determine machine name");
}

Request preferences(const fs::path& profile) {
    const auto file = profile / "settings.json";
    if (fs::exists(file)) return decode_control(read_small(file, kMaxPayloadBytes));
    Request prefs{};
    prefs.action = Action::Resume;
    prefs.name = hostname();
    return prefs;
}

void save(const fs::path& profile, const Request& prefs) {
    atomic_text(profile / "settings.json", encode_control(prefs));
}

std::vector<Announcement> find_hosts(const std::string& name, const Endpoint& endpoint) {
    return net::discover(name, 750ms, {endpoint.address.empty() ? "255.255.255.255" : endpoint.address, endpoint.port});
}

JsonValue discovery(const std::vector<Announcement>& nodes) {
    JsonWriter w(false);
    w.object().key("nodes").array();
    for (const auto& node : nodes)
        w.object().field("name", node.name).field("address", node.endpoint.address)
            .field("port", node.endpoint.port).field("protocol", node.protocol).end();
    return json_parse(w.end().end().str());
}

JsonValue cache_info(const CacheUsage& u) {
    return json_parse(JsonWriter(false).object().field_raw("complete", std::to_string(u.complete))
        .field_raw("partial", std::to_string(u.partial)).field_raw("pinned", std::to_string(u.pinned)).end().str());
}

void write_machine(JsonWriter& w, const std::string& name, const Machine& m, bool local, bool paired,
                   const std::string& revision) {
    const auto& info = m.info;
    const auto& r = info.resources;
    w.object().field("name", name).field("local", local).field("online", m.online).field("paired", paired)
        .field("paused", m.paused || info.paused).field("cores", static_cast<int>(r.cores))
        .field("cpu_name", info.cpu_name).field("total_cores", static_cast<int>(info.total_cores))
        .field_raw("total_ram", std::to_string(info.total_ram)).field_raw("total_disk", std::to_string(info.total_disk))
        .field_raw("ram_bytes", std::to_string(r.ram_bytes)).field_raw("disk_bytes", std::to_string(r.disk_bytes))
        .field_raw("cache_bytes", std::to_string(info.cache.complete)).field_raw("pinned_bytes", std::to_string(info.cache.pinned))
        .field_raw("partial_bytes", std::to_string(info.cache.partial)).key("gpus").array();
    for (std::size_t i = 0; i < r.gpu_vram.size(); ++i)
        w.object().field("index", static_cast<int>(i)).field("name", i < info.gpu_names.size() ? info.gpu_names[i] : "")
            .field("uuid", i < info.gpu_uuids.size() ? info.gpu_uuids[i] : "")
            .field("driver", i < info.gpu_drivers.size() ? info.gpu_drivers[i] : "")
            .field_raw("total_vram", std::to_string(i < info.gpu_totals.size() ? info.gpu_totals[i] : 0))
            .field_raw("vram_bytes", std::to_string(r.gpu_vram[i])).end();
    w.end().key("benchmarks").array();
    for (const auto& rate : m.rates) {
        w.object().field("capability", rate.capability).field("revision", rate.revision).field("driver", rate.driver)
            .field("per_second", rate.per_second).field("stale", rate.stale(info, revision));
        if (rate.gpu) w.field("gpu", int(*rate.gpu)); else w.field_raw("gpu", "null");
        w.end();
    }
    w.end().key("active").array();
    for (const auto& run : info.active)
        w.object().field("job", run.attempt.job).field("task", run.attempt.task).field("progress", run.progress).end();
    w.end().key("limits").object();
    if (m.limits.disk_bytes) w.field_raw("disk_bytes", std::to_string(*m.limits.disk_bytes));
    if (m.limits.ram_bytes) w.field_raw("ram_bytes", std::to_string(*m.limits.ram_bytes));
    if (m.limits.cores) w.field("cores", static_cast<int>(*m.limits.cores));
    if (m.limits.gpus) {
        w.key("gpus").array();
        for (auto id : *m.limits.gpus) w.value(static_cast<int>(id));
        w.end();
    }
    w.end().end();
}

void validate_limits(const Limits& limits, const Inventory& inventory) {
    if (limits.cores && *limits.cores > 65535) throw std::invalid_argument("invalid core limit");
    if (limits.gpus) {
        std::set<unsigned> unique;
        for (auto gpu : *limits.gpus)
            if (gpu >= inventory.resources.gpu_vram.size() || !unique.insert(gpu).second)
                throw std::invalid_argument("invalid or repeated GPU index");
    }
}

struct Session {
    fs::path profile;
    Request prefs;
    net::Settings settings;
    std::shared_ptr<net::Profile> identity;
    Execution execution;
    std::unique_ptr<Coordinator> coordinator;
    std::unique_ptr<net::Listener> listener;
    Worker worker;
    Endpoint address;
    std::string peer;
    std::atomic_bool quit{false}, online{false};
    std::future<void> network, local;
    std::mutex error_mutex;
    std::string error;

    Session(const fs::path& dir, const fs::path& storage, const fs::path& exe, const std::string& version, Request p)
        : profile(dir), prefs(std::move(p)), settings{prefs.name, version},
          identity(std::make_shared<net::Profile>(dir)),
          execution(prefs.name, storage, exe, prefs.limits, prefs.action == Action::Pause),
          worker(execution.hooks(), profile) {}

    ~Session() {
        quit = true;
        if (listener) listener->stop();
        if (network.valid()) network.wait();
        if (local.valid()) local.wait();
    }

    void note(std::string message) {
        std::lock_guard<std::mutex> lock(error_mutex);
        error = std::move(message);
    }

    void accept() {
        std::map<std::string, std::future<void>> connections;
        while (!quit) {
            auto ch = listener->accept(100ms);
            if (!ch) continue;
            const auto name = ch->peer_name();
            auto& active = connections[name];
            if (active.valid() && active.wait_for(0s) != std::future_status::ready) continue;
            active = std::async(std::launch::async, [this, ch = std::move(ch), name] {
                try { serve_peer(*ch, coordinator->hooks(name), quit); }
                catch (const std::exception& e) { if (!quit) note(name + ": " + e.what()); }
                coordinator->disconnected(name);
            });
        }
    }

    void host(const Endpoint& bind, const fs::path& storage) {
        const auto pinned = identity->peers();
        if (std::find(pinned.begin(), pinned.end(), prefs.name) != pinned.end())
            throw std::invalid_argument("machine name is already paired");
        coordinator = std::make_unique<Coordinator>(storage, execution.store(), settings.name, settings.revision);
        listener = std::make_unique<net::Listener>(identity, settings, bind);
        address = listener->endpoint();
        network = std::async(std::launch::async, [this] {
            try { accept(); } catch (const std::exception& e) { note(e.what()); quit = true; }
        });
        local = std::async(std::launch::async, [this] {
            const auto hooks = coordinator->hooks(settings.name);
            while (!quit) {
                try { worker.local(hooks, quit); }
                catch (const std::exception& e) {
                    coordinator->disconnected(settings.name);
                    note(e.what());
                    if (!quit) std::this_thread::sleep_for(500ms);
                }
            }
        });
    }

    void join(const Request& r) {
        address = r.endpoint;
        const auto last = profile / "coordinator.json";
        if (r.code.empty()) {
            if (!fs::exists(last)) throw std::invalid_argument("no saved coordinator; use a new pairing code");
            const auto saved = decode_control(read_small(last, kMaxPayloadBytes));
            peer = saved.name;
            if (address.address.empty()) address = saved.endpoint;
        } else if (address.address.empty()) {
            const auto nodes = find_hosts(prefs.name, address);
            if (nodes.size() != 1) throw std::invalid_argument("specify a coordinator address");
            address = nodes.front().endpoint;
        }
        const auto remember = [&](const std::string& name) {
            Request saved{};
            saved.action = Action::Join;
            saved.name = name;
            saved.endpoint = address;
            atomic_text(last, encode_control(saved));
        };
        // Pairing can publish a pin even if confirmation is lost. Drop receipts for
        // unpinned names before a replacement coordinator can take one of those names.
        if (!r.code.empty()) worker.keep_paired_clear_receipts(identity->peers());
        std::unique_ptr<net::Channel> first;
        try {
            first = net::dial(identity, settings, address, peer, r.code);
        } catch (const net::PairingUnconfirmed& e) {
            remember(e.peer_name);
            save(profile, prefs);
            throw;
        }
        peer = first->peer_name();
        remember(peer);
        online = true;
        network = std::async(std::launch::async, [this, channel = std::move(first)]() mutable {
            while (!quit) {
                try {
                    if (!channel) channel = net::dial(identity, settings, address, peer, {}, 10s, &quit);
                    online = true;
                    note({});
                    worker.connect(*channel, quit);
                } catch (const std::exception& e) { if (!quit) note(e.what()); }
                online = false;
                channel.reset();
                for (int i = 0; i < 10 && !quit; ++i) std::this_thread::sleep_for(100ms);
            }
        });
    }

    JsonValue nodes() {
        JsonWriter w(false);
        w.object().field("role", listener ? "host" : !peer.empty() ? "worker" : "idle").field("name", prefs.name)
            .field("port", listener || !peer.empty() ? int(address.port) : 0).field("address", address.address);
        { std::lock_guard<std::mutex> lock(error_mutex); w.field("error", error); }
        w.key("nodes").array();
        auto machines = coordinator ? coordinator->machines() : std::map<std::string, Machine>{};
        write_machine(w, prefs.name, {execution.inventory(), prefs.limits, prefs.action == Action::Pause, true,
            std::move(machines[prefs.name].rates)}, true, false, settings.revision);
        const auto paired = identity->peers();
        for (const auto& name : paired) {
            const auto it = machines.find(name);
            if (it != machines.end()) write_machine(w, name, it->second, false, true, settings.revision);
            else {
                Machine m;
                m.online = name == peer && online;
                write_machine(w, name, m, false, true, settings.revision);
            }
        }
        if (listener) for (const auto& a : listener->discovered_nodes()) {
            if (a.name == prefs.name || std::find(paired.begin(), paired.end(), a.name) != paired.end()) continue;
            write_machine(w, a.name, {}, false, false, settings.revision);
        }
        return json_parse(w.end().end().str());
    }

    JsonValue perform(const Request& r) {
        if (r.action == Action::Nodes) return nodes();
        if (r.action == Action::Remove) {
            if (r.name.empty() || r.name == prefs.name) throw std::invalid_argument("select a paired machine");
            if (coordinator) {
                const auto paired = identity->peers();
                if (std::find(paired.begin(), paired.end(), r.name) == paired.end())
                    throw std::invalid_argument("machine is not paired");
                // Persist withdrawal of the old clear before allowing a new pairing.
                coordinator->remove(r.name);
            }
            if (!identity->remove(r.name)) throw std::invalid_argument("machine is not paired");
            if (peer == r.name) quit = true;
            return json_parse("{}");
        }
        if ((r.action == Action::Limits || r.action == Action::Pause || r.action == Action::Resume || r.action == Action::Cache)
            && r.job_id.empty()) {
            if (r.name.empty() || r.name == prefs.name) {
                if (r.action == Action::Cache) {
                    if (r.clear_cache) execution.store().clear_unpinned();
                    return cache_info(execution.store().usage());
                }
                Request next = prefs;
                if (r.action == Action::Limits) { validate_limits(r.limits, execution.inventory()); next.limits = r.limits; }
                else next.action = r.action;
                execution.configure(next.limits, next.action == Action::Pause);
                save(profile, next);
                prefs = std::move(next);
            } else {
                if (!coordinator) throw std::invalid_argument("only a host can manage other machines");
                const auto machines = coordinator->machines();
                const auto m = machines.find(r.name);
                if (m == machines.end() || !m->second.online) throw std::invalid_argument("machine is not connected");
                if (r.action == Action::Limits) validate_limits(r.limits, m->second.info);
                coordinator->control(r.name, r);
                if (r.action == Action::Cache) return cache_info(m->second.info.cache);
            }
            return json_parse("{}");
        }
        if (!listener) throw std::invalid_argument("start a cluster host first");
        switch (r.action) {
        case Action::Code: return json_parse(JsonWriter(false).object().field("code", listener->issue_code()).end().str());
        case Action::Benchmark: case Action::Models:
        case Action::Preview: case Action::Run: case Action::Cancel: case Action::Resume: case Action::Status:
            return coordinator->job(r);
        default: throw std::invalid_argument("unsupported cluster request");
        }
    }
};

}  // namespace

struct Controller::Impl {
    fs::path profile, exe, storage;
    std::string version;
    std::mutex entry, actions;
    std::atomic_bool running{false};
    std::unique_ptr<Session> session;
    std::unique_ptr<LocalControl> server;
    std::future<void> retired;

    Impl(fs::path dir, fs::path executable, std::string revision, fs::path cache)
        : profile(std::move(dir)), exe(std::move(executable)), storage(std::move(cache)), version(std::move(revision)) {}

    ~Impl() {
        std::unique_ptr<LocalControl> owner;
        { std::lock_guard<std::mutex> lock(actions); owner = std::move(server); }
        owner.reset();
        if (retired.valid()) retired.wait();
    }

    void stop() {
        session.reset();
        // A forwarded command runs on one of the server threads being joined.
        retired = std::async(std::launch::async, [owner = std::move(server)]() mutable { owner.reset(); });
        running = false;
    }

    Reply dispatch(const Request& r) try {
        std::lock_guard<std::mutex> lock(actions);
        if (!session) throw std::runtime_error("cluster owner is stopping");
        if (r.action == Action::Find) return {true, {}, discovery(find_hosts(session->prefs.name, r.endpoint))};
        if (r.action == Action::StopHost || r.action == Action::Leave) {
            if ((r.action == Action::StopHost) != bool(session->listener)) throw std::invalid_argument("wrong cluster role");
            stop();
            return {true, {}, json_parse("{}")};
        }
        if (r.action == Action::Join || r.action == Action::Host) throw std::invalid_argument("this profile is already active");
        auto data = session->perform(r);
        if (session->quit) stop();
        return {true, {}, std::move(data)};
    } catch (const PlacementError& e) {
        JsonWriter w(false);
        w.object();
        write_placement(w, e.task, e.refusals, e.mixed);
        return {false, e.what(), json_parse(w.end().str())};
    }

    Reply execute(const Request& r) {
        std::lock_guard<std::mutex> gate(entry);
        if (running) return dispatch(r);
        if (retired.valid()) retired.get();
        if (auto response = LocalControl::forward(profile, r)) return std::move(*response);
        auto prefs = preferences(profile);
        if (r.action == Action::Find) return {true, {}, discovery(find_hosts(prefs.name, r.endpoint))};
        const bool start = r.action == Action::Host || r.action == Action::Join;
        if (!start && r.action != Action::Nodes && r.action != Action::Limits && r.action != Action::Pause &&
            r.action != Action::Resume && r.action != Action::Cache && r.action != Action::Remove)
            throw std::invalid_argument("no active cluster in this profile");
        if (start && !r.name.empty()) prefs.name = r.name;
        std::unique_lock<std::mutex> lock(actions);
        auto control = std::make_unique<LocalControl>(profile, [this](const Request& q) { return dispatch(q); });
        try {
            auto next = std::make_unique<Session>(profile, storage, exe, version, prefs);
            if (!start) {
                auto data = next->perform(r);
                lock.unlock();
                return {true, {}, std::move(data)};
            }
            if (r.action == Action::Host) next->host(r.endpoint, storage);
            else next->join(r);
            save(profile, prefs);
            const auto data = JsonWriter(false).object().field("name", prefs.name).field("address", next->address.address)
                .field("port", next->address.port).field("peer", next->peer).end().str();
            session = std::move(next);
            server = std::move(control);
            running = true;
            return {true, {}, json_parse(data)};
        } catch (...) { if (lock.owns_lock()) lock.unlock(); throw; }
    }
};

Controller::Controller(fs::path profile, fs::path executable, std::string revision, fs::path storage)
    : impl_(std::make_unique<Impl>(std::move(profile), std::move(executable), std::move(revision), std::move(storage))) {}
Controller::~Controller() = default;
bool Controller::hosting() const { return impl_->running; }
Reply Controller::execute(const Request& request) {
    try { return impl_->execute(request); }
    catch (const std::exception& e) { return {false, e.what(), {}}; }
}

Controller& application() {
    static Controller controller(fs::u8path(app::config_dir()) / "cluster", fs::u8path(app::exe_path()),
                                 SS_VERSION, fs::u8path(app::cache_dir()) / "cluster");
    return controller;
}

}  // namespace spirula::cluster
