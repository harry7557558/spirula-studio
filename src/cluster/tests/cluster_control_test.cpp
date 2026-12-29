#include "cluster/LocalControl.h"

#include "cluster/net/Net.h"
#include "cluster/net/Socket.h"
#include "core/FileLock.h"

#include <atomic>
#include <cstdio>
#include <stdexcept>

using namespace spirula::cluster;
using namespace std::chrono_literals;
namespace fs = std::filesystem;

void require(bool ok, const char* what) {
    if (!ok) throw std::runtime_error(what);
}

struct ProfileDir {
    fs::path path = fs::temp_directory_path() / ("spirula-control-" + net::random_token().substr(0, 16));
    ~ProfileDir() { std::error_code ec; fs::remove_all(path, ec); }
};

int main() try {
    std::atomic_int calls{0};
    LocalServer server([&](std::string_view bytes) {
        ++calls;
        return std::string(bytes);
    });
    const auto& addr = server.address();
    auto empty = net::Socket::connect({"127.0.0.1", addr.port}, net::Clock::now() + 1s);
    const std::string unauthenticated(128, 'x');
    empty.write_exact(unauthenticated.data(), unauthenticated.size(), net::Clock::now() + 1s);
    char challenge[64];
    require(empty.read_exact(challenge, sizeof challenge, net::Clock::now() + 1s), "missing challenge");
    bool refused = false;
    try { (void)empty.read_exact(challenge, 1, net::Clock::now() + 1s); }
    catch (const std::runtime_error&) { refused = true; }
    require(refused && calls == 0, "command without a secret reached the handler");
    refused = false;
    try { local_call({addr.port, net::random_token()}, "stop", 2s); }
    catch (const std::exception&) { refused = true; }
    require(refused && calls == 0, "wrong profile was allowed to stop the host");
    auto stalled = net::Socket::connect({"127.0.0.1", addr.port}, net::Clock::now() + 1s);
    require(stalled.read_exact(challenge, sizeof challenge, net::Clock::now() + 1s), "no pending connection");
    const std::string binary("abc\0def", 7);
    require(local_call(addr, binary, 1s) == binary && calls == 1, "a stalled caller blocked the next one");
    stalled.shutdown();

    ProfileDir profile, other;
    Request r{};
    r.action = Action::Preview;
    r.job_id = "job-1";
    r.nodes = {u8"測試", "machine B"};
    r.benchmarks = {Benchmark::Disk, Benchmark::Extract, Benchmark::Train};
    r.mixed_gpus = true;
    r.limits.disk_bytes = UINT64_MAX;
    r.limits.cores = 8;
    r.limits.gpus.emplace();
    require(!LocalControl::forward(profile.path, r), "absent owner reported as active");
    {
        LocalControl host(profile.path, [&](const Request& req) -> Reply {
            if (req.action == Action::Cancel) return {false, "already published", {}};
            require(req.action == Action::Preview && req.job_id == "job-1" && req.limits.disk_bytes == UINT64_MAX &&
                    !req.limits.ram_bytes && req.limits.cores == 8u && req.limits.gpus && req.limits.gpus->empty() &&
                    req.nodes == std::vector<std::string>({u8"測試", "machine B"}) &&
                    req.mixed_gpus && req.benchmarks == r.benchmarks, "request changed");
            JsonValue data;
            data.type = JsonValue::Type::String;
            data.str = req.job_file.u8string();
            return {true, {}, std::move(data)};
        });
        bool busy = false;
        try { LocalControl duplicate(profile.path, [](const Request&) { return Reply{}; }); }
        catch (const spirula::FileLock::Busy&) { busy = true; }
        require(busy, "second coordinator acquired the same profile");
        require(!LocalControl::forward(other.path, r), "another profile reached this host");
        for (const auto* path : {u8R"(D:\3D scans\模型\job.json)", u8"/tmp/données/模型/job.json"}) {
            r.job_file = fs::u8path(path);
            const auto reply = LocalControl::forward(profile.path, r);
            require(reply && reply->ok && reply->data.as_string() == path, "job path or options changed");
        }
        r.action = Action::Cancel;
        const auto error = LocalControl::forward(profile.path, r);
        require(error && !error->ok && error->error == "already published", "lost controller refusal");
    }
    require(!LocalControl::forward(profile.path, r), "dead host still owns profile");
    std::puts("Loopback secret, ownership, simultaneous callers, Windows and POSIX paths passed");
    return 0;
} catch (const std::exception& e) {
    std::fprintf(stderr, "%s\n", e.what());
    return 1;
}
