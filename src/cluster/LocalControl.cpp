#include "cluster/LocalControl.h"

#include "cluster/jobs/TaskFields.h"
#include "core/AtomicFile.h"
#include "core/FileLock.h"
#include "data/JsonWrite.h"

#include <charconv>
#include <fstream>
#include <limits>
#include <stdexcept>

namespace spirula::cluster {
namespace {
namespace fs = std::filesystem;
using namespace jobs_detail;
using Type = JsonValue::Type;
constexpr int control_format = 1;  // Also stored in machine preferences, independent of the LAN wire.

void require(bool ok) {
    if (!ok) throw std::runtime_error("invalid local control record");
}

}  // namespace

std::string encode_control(const Request& r) {
    JsonWriter w(false);
    w.object().field("version", control_format).field("action", static_cast<int>(r.action))
        .field("address", r.endpoint.address).field("port", r.endpoint.port)
        .field("name", r.name).field("code", r.code).field("job", r.job_id)
        .field("path", r.job_file.u8string()).field("all", r.all).field("clear", r.clear_cache);
    if (r.mixed_gpus) w.field("mixed_gpus", true);
    w.key("nodes").array();
    for (const auto& name : r.nodes) w.value(name);
    w.end().key("bench").array();
    for (const auto kind : r.benchmarks) w.value(static_cast<int>(kind));
    w.end();
    const auto limit = [&](const char* key, auto value) {
        if (value) w.field(key, std::to_string(*value));
        else w.field_raw(key, "null");
    };
    limit("disk", r.limits.disk_bytes);
    limit("ram", r.limits.ram_bytes);
    limit("cores", r.limits.cores);
    if (r.limits.gpus) {
        w.key("gpus").array();
        for (const auto gpu : *r.limits.gpus) w.value(static_cast<long long>(gpu));
        w.end();
    } else w.field_raw("gpus", "null");
    return w.end().str();
}

Request decode_control(std::string_view request) {
    const auto v = parse_record(request, kMaxPayloadBytes);
    const auto gpu_key = v.has("mixed_gpus") ? "mixed_gpus" : nullptr;
    if (gpu_key)
        check_fields(v, {"version", "action", "address", "port", "name", "code", "job", "path", "all", "clear",
                         "nodes", "bench", "disk", "ram", "cores", "gpus", gpu_key});
    else check_fields(v, {"version", "action", "address", "port", "name", "code", "job", "path", "all", "clear",
                          "nodes", "bench", "disk", "ram", "cores", "gpus"});
    if (field(v, "version", Type::Number).num != control_format)
        throw std::runtime_error("local control versions do not match");
    Request r{};
    r.action = static_cast<Action>(count(field(v, "action", Type::Number), static_cast<unsigned>(Action::Cache)));
    r.endpoint.address = field(v, "address", Type::String).str;
    r.endpoint.port = static_cast<std::uint16_t>(count(field(v, "port", Type::Number), UINT16_MAX));
    r.name = field(v, "name", Type::String).str;
    r.code = field(v, "code", Type::String).str;
    r.job_id = field(v, "job", Type::String).str;
    const auto& path = field(v, "path", Type::String).str;
    require(path.find('\0') == std::string::npos);
    r.job_file = fs::u8path(path);
    r.all = field(v, "all", Type::Bool).b;
    r.clear_cache = field(v, "clear", Type::Bool).b;
    if (gpu_key) r.mixed_gpus = field(v, gpu_key, Type::Bool).b;
    for (const auto& node : field(v, "nodes", Type::Array).arr) {
        require(node.type == Type::String);
        r.nodes.push_back(node.str);
    }
    for (const auto& kind : field(v, "bench", Type::Array).arr) {
        require(kind.type == Type::Number);
        r.benchmarks.push_back(static_cast<Benchmark>(count(kind, static_cast<unsigned>(Benchmark::Mesh))));
    }
    const auto limit = [&](const char* key) -> std::optional<std::uint64_t> {
        if (v.find(key)->is_null()) return {};
        return decimal(field(v, key, Type::String));
    };
    r.limits.disk_bytes = limit("disk");
    r.limits.ram_bytes = limit("ram");
    if (auto cores = limit("cores")) {
        require(*cores <= (std::numeric_limits<unsigned>::max)());
        r.limits.cores = static_cast<unsigned>(*cores);
    }
    if (!v.find("gpus")->is_null()) {
        auto& gpus = r.limits.gpus.emplace();
        for (const auto& gpu : field(v, "gpus", Type::Array).arr) {
            require(gpu.type == Type::Number);
            gpus.push_back(count(gpu, (std::numeric_limits<unsigned>::max)()));
        }
    }
    return r;
}

namespace {
std::string encode_reply(const Reply& reply) {
    JsonWriter w(false);
    w.object().field("ok", reply.ok).field("error", reply.error).key("data");
    json_write(w, reply.data);
    return w.end().str();
}

fs::path private_directory(const fs::path& profile) {
    if (profile.empty()) throw std::invalid_argument("missing user profile");
    fs::create_directories(profile);
    const auto dir = profile / "control";
#ifdef _WIN32
    fs::create_directory(dir);
    const auto attr = GetFileAttributesW(dir.c_str());
    if (attr == INVALID_FILE_ATTRIBUTES || (attr & FILE_ATTRIBUTE_REPARSE_POINT) || !(attr & FILE_ATTRIBUTE_DIRECTORY))
        throw std::runtime_error("invalid control directory");
#else
    if (::mkdir(dir.c_str(), 0700) != 0 && errno != EEXIST)
        throw std::system_error(errno, std::generic_category(), "cannot create private control directory");
    struct stat st{};
    if (::lstat(dir.c_str(), &st) || !S_ISDIR(st.st_mode) || st.st_uid != geteuid() || (st.st_mode & 0077))
        throw std::runtime_error("control directory must be private to its owner");
#endif
    return dir;
}

LocalAddress read_address(const fs::path& path) {
    if (!fs::is_regular_file(fs::symlink_status(path))) throw std::runtime_error("local host is not ready");
    std::ifstream in(path, std::ios::binary);
    char record[71];
    in.read(record, sizeof record);
    const auto length = in.gcount();
    require(in.eof() && !in.bad() && length >= 66 && length <= 70);
    const auto split = record + length - 65;
    std::uint16_t port = 0;
    const auto parsed = std::from_chars(record, split, port);
    require(parsed.ec == std::errc{} && parsed.ptr == split && port && *split == ' ');
    return {port, std::string(split + 1, 64)};
}

}  // namespace

void LocalServer::publish(const fs::path& profile) const {
    const auto record = std::to_string(address().port) + " " + address().secret;
    if (!write_file_atomic(private_directory(profile) / "endpoint", record.data(), record.size(), {},
                           FileSync::BeforePublish))
        throw std::runtime_error("cannot publish local control address");
}

LocalAddress LocalServer::locate(const fs::path& profile) {
    return read_address(private_directory(profile) / "endpoint");
}

struct LocalControl::Impl {
    fs::path dir;
    FileLock ownership;
    LocalServer server;

    Impl(const fs::path& profile, std::function<Reply(const Request&)> execute)
        : dir(private_directory(profile)), ownership(dir / "lock"),
          server([execute = std::move(execute)](std::string_view bytes) {
              try { return encode_reply(execute(decode_control(bytes))); }
              catch (const std::exception& e) { return encode_reply({false, e.what(), {}}); }
          }) {
        server.publish(profile);
    }
    ~Impl() {
        std::error_code ec;
        fs::remove(dir / "endpoint", ec);
    }
};

LocalControl::LocalControl(const fs::path& profile, std::function<Reply(const Request&)> execute)
    : impl_(std::make_unique<Impl>(profile, std::move(execute))) {}
LocalControl::~LocalControl() = default;

std::optional<Reply> LocalControl::forward(const fs::path& profile, const Request& request) {
    const auto dir = private_directory(profile);
    try {
        const FileLock no_owner(dir / "lock");
        return std::nullopt;
    } catch (const FileLock::Busy&) {
        auto bytes = local_call(read_address(dir / "endpoint"), encode_control(request), std::chrono::minutes(5));
        auto v = parse_record(bytes, kMaxPayloadBytes);
        check_fields(v, {"ok", "error", "data"});
        Reply reply{field(v, "ok", Type::Bool).b, field(v, "error", Type::String).str, {}};
        for (auto& [key, data] : v.obj) if (key == "data") reply.data = std::move(data);
        return reply;
    }
}

}  // namespace spirula::cluster
