#include "app/Tools.h"
#include "app/cluster/Application.h"
#include "app/cluster/PlacementText.h"
#if defined(SS_TOOL_GUI) && defined(SS_TOOL_SFM)
#include "app/gui/MachineCapture.h"
#endif
#include "cluster/training/BenchmarkJobs.h"
#include "data/JsonWrite.h"
#include "i18n/TimeFormat.h"
#include "i18n/catalog/Cli.h"
#include "i18n/catalog/ClusterCli.h"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <set>
#include <stdexcept>
#include <string_view>
#include <thread>
#include <utility>

#ifdef _WIN32
#include <conio.h>
#include <io.h>
#else
#include <termios.h>
#include <unistd.h>
#endif

namespace {
using namespace spirula::cluster;
using spirula::i18n::format;
using spirula::i18n::Msg;
namespace msg = spirula::i18n::msg::cluster_cli;
namespace cli = spirula::i18n::msg::cli;

void note(const Msg& m, std::initializer_list<spirula::i18n::Arg> args = {}) {
    for (const auto& line : spirula::i18n::wrap(format(m, args), 76)) std::puts(line.c_str());
}

void help() {
    std::printf("%s COMMAND [--json]\n\n", app::program_name().c_str());
    note(msg::summary);
    std::puts("  host [--name NAME] [--bind ADDRESS] [--port PORT]\n"
              "  host --stop\n"
              "  code\n"
              "  find [--port PORT]\n"
              "  join [ADDRESS] [--name NAME] [--port PORT] [--reconnect]\n"
              "  leave");
    note(msg::pair_help);
    note(msg::reconnect_help);
    std::puts("\n  nodes\n"
              "  limits [NODE] [--disk BYTES] [--ram BYTES] [--cores N] [--gpus 0,1|none]\n"
              "  limits [NODE] --reset\n"
              "  pause [NODE]\n"
              "  resume [NODE]\n"
              "  remove NODE\n"
              "  models [NODE]\n"
              "  cache [NODE] [--clear]");
    note(msg::node_help);
    note(msg::limits_help);
    std::puts("\n  bench [NODES|--all] [--only TEST ...]");
    std::printf("    --only:");
    for (const auto* name : kBenchmarkNames) std::printf(" %s", name);
    std::puts("");
    std::string defaults;
    for (const auto test : kRecommendedBenchmarks) {
        if (!defaults.empty()) defaults += ", ";
        defaults += kBenchmarkNames[static_cast<unsigned>(test)];
    }
    note(msg::bench_help, {defaults});
    std::puts("\n  run JOB.json [--preview] [--mixed-gpus] [--nodes NODE ...]\n"
              "  status [JOB]\n"
              "  cancel JOB\n"
              "  resume --job JOB [--nodes NODE ...]");
    note(msg::job_help);
    note(msg::split_training_help);
    note(msg::split_training_warning, {"2-254"});
    note(msg::mixed_help);
    note(msg::json_help);
}

struct UsageError {
    const Msg& reason = msg::bad_args;
};

void require(bool valid, const Msg& reason = msg::bad_args) {
    if (!valid) throw UsageError{reason};
}

template<class T>
T number(std::string_view text) {
    T value{};
    const auto end = text.data() + text.size();
    const auto result = std::from_chars(text.data(), end, value);
    require(result.ec == std::errc{} && result.ptr == end);
    return value;
}

template<class F>
void list(std::string_view text, F append, const Msg& reason = msg::bad_args) {
    for (;;) {
        const auto comma = text.find(',');
        require(!text.empty() && comma != 0, reason);
        append(text.substr(0, comma));
        if (comma == text.npos) return;
        text.remove_prefix(comma + 1);
    }
}

// Only a terminal gets a prompt. Never put the code in argv or echo bad input.
std::string read_code() {
#ifdef _WIN32
    const bool terminal = _isatty(_fileno(stdin)) != 0;
#else
    const bool terminal = isatty(STDIN_FILENO) != 0;
    termios saved{};
    if (terminal) {
        if (tcgetattr(STDIN_FILENO, &saved)) throw std::runtime_error(msg::code_error.get());
        auto mode = saved;
        mode.c_lflag &= ~(ECHO | ICANON | ISIG);
        mode.c_cc[VMIN] = 1;
        mode.c_cc[VTIME] = 0;
        if (tcsetattr(STDIN_FILENO, TCSAFLUSH, &mode)) throw std::runtime_error(msg::code_error.get());
    }
#endif
    if (terminal) {
        std::fprintf(stderr, "%s ", msg::code_prompt.get());
        std::fflush(stderr);
    }
    char code[10];  // XXXX-XXXX and one extra byte to detect overflow.
    std::size_t n = 0;
    while (n < sizeof code) {
#ifdef _WIN32
        const int ch = terminal ? _getch() : std::getc(stdin);
#else
        const int ch = std::getc(stdin);
#endif
        if (ch == EOF || ch == '\n' || ch == '\r') break;
        if (terminal && (ch == '\b' || ch == 127)) {
            if (n) --n;
        } else if (ch < ' ' || ch > '~') {
            n = 0;
            break;
        } else code[n++] = static_cast<char>(ch);
    }
    if (terminal) {
#ifndef _WIN32
        if (tcsetattr(STDIN_FILENO, TCSAFLUSH, &saved)) throw std::runtime_error(msg::code_error.get());
#endif
        std::fputc('\n', stderr);
    }
    // In particular, empty input must never select pinned reconnect.
    if ((n != 8 && n != 9) || std::ferror(stdin)) throw std::runtime_error(msg::code_error.get());
    return {code, n};
}

struct Command {
    Request request{};
    bool json = false;
    bool inspect = false;
};

Command parse(int argc, char** argv) {
    Command cmd;
    auto& r = cmd.request;
    int i = 1;
    if (std::string_view(argv[i]) == "--json") {
        cmd.json = true;
        require(++i < argc);
    }
    const std::string_view action = argv[i++];
    std::set<std::string_view> flags;
    std::string_view positional;
    const auto value = [&](const Msg& reason = msg::bad_args) -> std::string_view {
        require(i < argc && argv[i][0] && argv[i][0] != '-', reason);
        return argv[i++];
    };
    const auto add_nodes = [&]() {
        list(value(msg::bad_nodes), [&](std::string_view node) {
            require(node.front() != '-' && node.find_first_not_of(" \t\r\n") != node.npos &&
                    std::find(r.nodes.begin(), r.nodes.end(), node) == r.nodes.end(), msg::bad_nodes);
            r.nodes.emplace_back(node);
        }, msg::bad_nodes);
    };
    while (i < argc) {
        if (argv[i][0] != '-') {
            if (action == "bench") {
                require(!r.all && r.benchmarks.empty(), msg::bench_targets);
                add_nodes();
                continue;
            }
            require(positional.empty());
            positional = value();
            continue;
        }
        const std::string_view flag = argv[i++];
        require(flags.insert(flag).second, flag == "--only" ? msg::bad_tests :
                flag == "--all" ? msg::bench_targets : msg::bad_args);
        if (flag == "--json") {
            require(!cmd.json);
            cmd.json = true;
        } else if ((action == "host" || action == "join") && flag == "--name") r.name = value();
        else if ((action == "host" || action == "join" || action == "find") && flag == "--port") {
            r.endpoint.port = number<std::uint16_t>(value());
            require(r.endpoint.port || action == "host");
        } else if (action == "host" && flag == "--bind") r.endpoint.address = value();
        else if (action == "cache" && flag == "--clear") r.clear_cache = true;
        else if (action == "resume" && flag == "--job") r.job_id = value();
        else if (action == "run" && flag == "--mixed-gpus") r.mixed_gpus = true;
        else if (action == "bench" && flag == "--all") {
            require(r.nodes.empty(), msg::bench_targets);
            r.all = true;
        } else if (action == "bench" && flag == "--only") {
            do {
                list(value(msg::bad_tests), [&](std::string_view name) {
                    const auto it = std::find(kBenchmarkNames.begin(), kBenchmarkNames.end(), name);
                    require(it != kBenchmarkNames.end(), msg::bad_tests);
                    const auto test = static_cast<Benchmark>(it - kBenchmarkNames.begin());
                    require(std::find(r.benchmarks.begin(), r.benchmarks.end(), test) == r.benchmarks.end(),
                            msg::bad_tests);
                    r.benchmarks.push_back(test);
                }, msg::bad_tests);
            } while (i < argc && argv[i][0] != '-');
        } else if ((action == "run" || action == "resume") && flag == "--nodes") {
            do { add_nodes(); } while (i < argc && argv[i][0] != '-');
        } else if (action == "limits" && flag == "--disk") r.limits.disk_bytes = number<std::uint64_t>(value());
        else if (action == "limits" && flag == "--ram") r.limits.ram_bytes = number<std::uint64_t>(value());
        else if (action == "limits" && flag == "--cores") r.limits.cores = number<unsigned>(value());
        else if (action == "limits" && flag == "--gpus") {
            auto& gpus = r.limits.gpus.emplace();
            const auto ids = value();
            if (ids != "none") list(ids, [&](std::string_view id) {
                const auto gpu = number<unsigned>(id);
                require(std::find(gpus.begin(), gpus.end(), gpu) == gpus.end());
                gpus.push_back(gpu);
            });
        } else require((action == "host" && flag == "--stop") || (action == "join" && flag == "--reconnect") ||
                       (action == "run" && flag == "--preview") || (action == "limits" && flag == "--reset"));
    }
    flags.erase("--json");
    if (action == "join") {
        r.action = Action::Join;
        r.endpoint.address = positional;
        if (!flags.count("--reconnect")) r.code = read_code();
    } else if (action == "bench") {
        r.action = Action::Benchmark;
    } else if (action == "models") {
        require(positional.find(',') == positional.npos &&
                (positional.empty() || positional.find_first_not_of(" \t\r\n") != positional.npos));
        r.action = Action::Models;
        r.name = positional;
    } else if (action == "run") {
        require(!positional.empty());
        r.action = flags.count("--preview") ? Action::Preview : Action::Run;
        r.job_file = std::filesystem::absolute(std::filesystem::u8path(positional));
    } else if (action == "status" || action == "cancel") {
        require(action == "status" || !positional.empty());
        r.action = action == "status" ? Action::Status : Action::Cancel;
        r.job_id = positional;
    } else if (action == "limits") {
        require(!flags.count("--reset") || flags.size() == 1);
        cmd.inspect = flags.empty();
        r.action = cmd.inspect ? Action::Nodes : Action::Limits;
        r.name = positional;
    } else if (action == "resume") {
        require(r.job_id.empty() ? r.nodes.empty() : positional.empty());
        r.action = Action::Resume;
        r.name = positional;
    } else if (action == "cache" || action == "pause" || action == "remove") {
        require(action != "remove" || !positional.empty());
        r.action = action == "cache" ? Action::Cache : action == "pause" ? Action::Pause : Action::Remove;
        r.name = positional;
    } else {
        require(positional.empty());
        if (action == "host") {
            require(!flags.count("--stop") || flags.size() == 1);
            r.action = flags.count("--stop") ? Action::StopHost : Action::Host;
        } else if (action == "code") r.action = Action::Code;
        else if (action == "find") r.action = Action::Find;
        else if (action == "leave") r.action = Action::Leave;
        else if (action == "nodes") r.action = Action::Nodes;
        else throw UsageError{};
    }
    return cmd;
}

const JsonValue& field(const JsonValue& row, const char* key) {
    static const JsonValue empty;
    const auto* v = row.find(key);
    return v ? *v : empty;
}

// Keep each remote label or progress update on its own terminal line.
std::string text(std::string s) {
    for (char& c : s) if (static_cast<unsigned char>(c) < 32 || c == 127) c = ' ';
    return s;
}

std::string text(const JsonValue& row, const char* key) {
    return text(field(row, key).as_string());
}

std::string size_text(double bytes) {
    const char* unit = "B";
    for (const auto* next : {"KiB", "MiB", "GiB", "TiB"}) {
        if (bytes < 1024) break;
        bytes /= 1024;
        unit = next;
    }
    char buf[40];
    std::snprintf(buf, sizeof buf, "%.4g %s", bytes, unit);
    return buf;
}

void resources(const JsonValue& row) {
    const bool inventory = row.has("total_cores");
    if (inventory) std::printf("    CPU: %s\n    %s", text(row, "cpu_name").c_str(), msg::available.get());
    std::printf("    %s\n", format(msg::resources, {field(row, "cores").as_int(),
        size_text(row.get_double("ram_bytes", 0)), size_text(row.get_double("disk_bytes", 0))}).c_str());
    if (inventory) std::printf("    %s    %s\n", msg::total.get(), format(msg::resources,
        {field(row, "total_cores").as_int(), size_text(row.get_double("total_ram", 0)),
         size_text(row.get_double("total_disk", 0))}).c_str());
    if (row.has("vram_bytes")) std::printf("    VRAM: %s\n", size_text(row.get_double("vram_bytes", 0)).c_str());
    for (const auto& gpu : field(row, "gpus").arr) {
        std::printf("    GPU %.0f: %s  VRAM: %s / %s\n", gpu.get_double("index", 0), text(gpu, "name").c_str(),
                    size_text(gpu.get_double("vram_bytes", 0)).c_str(), size_text(gpu.get_double("total_vram", 0)).c_str());
        if (!field(gpu, "uuid").as_string().empty()) std::printf("      UUID: %s\n", text(gpu, "uuid").c_str());
        if (!field(gpu, "driver").as_string().empty())
            std::printf("      %s\n", format(msg::driver, {text(gpu, "driver")}).c_str());
    }
}

void capability(const JsonValue& row) {
    const auto name = text(row, "capability");
    if (!name.empty()) std::printf("  %s", name.c_str());
    if (!field(row, "gpu").is_null()) std::printf("  GPU %.0f", row.get_double("gpu", 0));
}

void benchmark(const JsonValue& row) {
    const auto& name = field(row, "capability").as_string();
    const auto speed = row.get_double("per_second", 0);
    const auto rate = name == "network" || name == "disk" ? size_text(speed) + "/s" :
        format(name == "train" ? msg::steps_sec : name == "match" ? msg::pairs_sec :
               name == "mesh" ? msg::runs_sec : msg::images_sec, {speed});
    std::printf("  ");
    capability(row);
    std::printf("  %s", rate.c_str());
    if (field(row, "stale").b) std::printf("  %s", msg::stale.get());
    std::printf("\n      Spirula: %s", text(row, "revision").c_str());
    if (!field(row, "driver").as_string().empty())
        std::printf("  %s", format(msg::driver, {text(row, "driver")}).c_str());
    std::puts("");
}

void nodes(const Command& cmd, const JsonValue& data) {
    const auto& name = cmd.request.name;
    bool found = false;
    for (const auto& node : field(data, "nodes").arr) {
        const bool local = field(node, "local").b;
        if (cmd.inspect && !(name.empty() ? local : text(node, "name") == name)) continue;
        found = true;
        std::printf("%s  %s", text(node, "name").c_str(), field(node, "online").b ? msg::online.get() : msg::offline.get());
        if (local) std::printf("  %s", msg::local.get());
        if (field(node, "paired").b) std::printf("  %s", msg::paired.get());
        if (field(node, "paused").b) std::printf("  %s", msg::paused.get());
        std::puts("");
        resources(node);
        for (const auto& row : field(node, "benchmarks").arr) benchmark(row);
        for (const auto& active : field(node, "active").arr)
            std::printf("    %s / %s  %s\n", text(active, "job").c_str(), text(active, "task").c_str(),
                        text(active, "progress").c_str());
    }
    if (!found) {
        if (cmd.inspect) throw std::runtime_error(msg::missing_node.get());
        std::puts(msg::no_nodes.get());
    }
}

const char* phase(const std::string& id) {
    if (id == "pending") return msg::pending.get();
    if (id == "active") return msg::active.get();
    if (id == "stopping") return msg::stopping.get();
    if (id == "completed") return msg::completed.get();
    if (id == "stopped") return msg::stopped.get();
    if (id == "failed") return msg::failed.get();
    if (id == "cancelled") return msg::cancelled.get();
    if (id == "blocked") return msg::blocked.get();
    return id.c_str();
}

void models(const JsonValue& data) {
    const auto& rows = field(data, "models").arr;
    if (rows.empty()) {
        std::puts(msg::no_models.get());
        return;
    }
    std::puts(format(msg::models, {text(data, "name")}).c_str());
    for (const auto& row : rows) {
        std::printf("  %s  %s  %s  %s", text(row, "id").c_str(), text(row, "file").c_str(),
                    size_text(row.get_double("bytes", 0)).c_str(),
                    field(row, "cached").b ? msg::cached.get() : msg::not_cached.get());
        if (field(row, "chosen").b) std::printf("  %s", msg::chosen.get());
        std::printf("\n    SHA-256: %s\n", text(row, "sha256").c_str());
    }
}

void finish_time(const JsonValue& row) {
    std::printf("%s", format(msg::finish, {spirula::i18n::format_duration_coarse(
        row.get_double("finish_seconds", -1))}).c_str());
    if (field(row, "estimated").b) std::printf("  %s", msg::estimated.get());
}

void preview(const JsonValue& data) {
    std::printf("  ");
    finish_time(data);
    const auto& local = field(data, "local_seconds");
    const auto comparison = local.is_null()
        ? text(placement_failure(field(data, "local"), field(data, "local_refusal").str))
        : spirula::i18n::format_duration_coarse(local.as_double());
    std::printf("\n  %s: %s\n", msg::local.get(), comparison.c_str());
    if (field(data, "slower").b) std::printf("  %s\n", msg::slower.get());
    if (!field(data, "gpu_model").as_string().empty()) std::printf("  GPU: %s\n", text(data, "gpu_model").c_str());
}

void show(const Command& cmd, const JsonValue& data) {
    const auto action = cmd.request.action;
    if (action == Action::Host || action == Action::Join) {
        std::puts(format(action == Action::Host ? msg::hosting : msg::joined,
            {text(data, "name"), text(data, "address"), field(data, "port").as_int()}).c_str());
    } else if (action == Action::Code) std::puts(text(data, "code").c_str());
    else if (action == Action::Find) {
        const auto& hosts = field(data, "nodes").arr;
        if (hosts.empty()) std::puts(msg::no_hosts.get());
        for (const auto& host : hosts)
            std::printf("%s  %s:%.0f  v%.0f\n", text(host, "name").c_str(), text(host, "address").c_str(),
                        host.get_double("port", 0), host.get_double("protocol", 0));
    } else if (action == Action::Cache) {
        std::puts(format(msg::cache, {size_text(data.get_double("complete", 0)),
            size_text(data.get_double("partial", 0)), size_text(data.get_double("pinned", 0))}).c_str());
    } else if (action == Action::Models) {
        models(data);
    } else if (data.has("tasks")) {
        std::puts(format(msg::job, {text(data, "job")}).c_str());
        if (const auto parts = field(data, "split_parts").as_int(); parts >= 2)
            note(msg::warning, {format(msg::split_training_warning, {parts})});
        if (!field(data, "output").as_string().empty()) std::printf("  %s\n", text(data, "output").c_str());
        if (action == Action::Preview) preview(data);
        for (const auto& task : field(data, "tasks").arr) {
            std::printf("  %s  %s", text(task, "id").c_str(), text(task, "node").c_str());
            capability(task);
            if (action == Action::Preview) {
                std::printf("\n    ");
                finish_time(task);
                std::printf("  %s\n", format(msg::transfer, {size_text(task.get_double("transfer_bytes", 0))}).c_str());
                resources(task);
                std::printf("    %s\n", format(msg::node_disk, {text(task, "node"),
                    size_text(task.get_double("node_disk_bytes", 0))}).c_str());
                preview_refusals(task, [](std::string reason) {
                    std::printf("    %s: %s\n", msg::blocked.get(), text(std::move(reason)).c_str());
                });
            } else {
                std::printf("  %s  %s\n", phase(text(task, "phase")),
                            format(msg::attempt, {field(task, "attempt").as_int()}).c_str());
                const auto seconds = task.get_double("seconds", 0);
                const auto bytes = task.get_double("transferred_bytes", 0);
                if (seconds > 0 || bytes > 0)
                    std::printf("    %s  %s\n", format(msg::elapsed, {spirula::i18n::format_duration(seconds)}).c_str(),
                                format(msg::transfer, {size_text(bytes)}).c_str());
                const auto warning = text(task, "speed_warning");
                if (!warning.empty()) std::printf("    %s\n", format(msg::warning, {warning}).c_str());
            }
            for (const auto* key : {"progress", "detail", "output"}) {
                const auto s = std::string_view(key) == "detail"
                    ? text(placement_failure(task, field(task, key).str)) : text(task, key);
                if (!s.empty()) std::printf("    %s\n", s.c_str());
            }
        }
    } else if (data.has("nodes")) nodes(cmd, data);
    else std::puts(msg::done.get());
}
}  // namespace

int spirula_cluster_main(int argc, char** argv) {
    app::set_program_name(argv[0], "spirula cluster");
    if (argc < 2 || std::string_view(argv[1]) == "help" ||
        std::any_of(argv + 1, argv + argc, [](std::string_view s) { return s == "--help" || s == "-h"; })) {
        help();
        return 0;
    }
    try {
        if (argc == 4 && std::string_view(argv[1]) == "--measure") {
            spirula::cluster::benchmark_child(argv[2], argv[3]);
            return 0;
        }
#if defined(SS_TOOL_GUI) && defined(SS_TOOL_SFM)
        if (argc == 4 && std::string_view(argv[1]) == "--prepare-native") {
            gui::prepare_machine_capture(std::filesystem::u8path(argv[2]), std::filesystem::u8path(argv[3]));
            return 0;
        }
        if (argc == 4 && std::string_view(argv[1]) == "--align-native") {
            gui::align_machine_capture(std::filesystem::u8path(argv[2]), std::filesystem::u8path(argv[3]));
            return 0;
        }
#endif
        const auto cmd = parse(argc, argv);
        auto& controller = application();
        const auto reply = controller.execute(cmd.request);
        if (!reply.ok) {
            if (!cmd.json && reply.data.has("placement"))
                throw std::runtime_error(text(placement_failure(reply.data, reply.error)));
            throw std::runtime_error(reply.error);
        }
        if (cmd.json) {
            JsonWriter out(false);
            json_write(out, reply.data);
            std::puts(out.str().c_str());
        } else show(cmd, reply.data);
        if (std::fflush(stdout) || std::ferror(stdout)) return 1;
        // A forwarded request never owns the session in this process.
        while (controller.hosting()) std::this_thread::sleep_for(std::chrono::milliseconds(200));
        return 0;
    } catch (const UsageError& error) {
        std::fprintf(stderr, "%s\n%s\n", format(cli::error_line, {error.reason.get()}).c_str(),
                     format(cli::usage_try_help, {app::program_name() + " --help"}).c_str());
        return 2;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "%s\n", format(cli::error_line, {e.what()}).c_str());
        return 1;
    }
}
