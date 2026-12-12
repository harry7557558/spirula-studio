// cpu_threads -- where the CPU thread limit comes from (--cpu-threads, then
// SS_CPU_THREADS, then gui.conf) and how core/HardwareThreads.h applies it.

#include "app/CpuThreads.h"
#include "core/HardwareThreads.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

int g_failures = 0;

void check(bool ok, const char* what) {
    std::printf("%s  %s\n", ok ? "ok  " : "BAD ", what);
    if (!ok) g_failures++;
}

void set_env(const char* name, const std::string& value) {
#ifdef _WIN32
    _putenv_s(name, value.c_str());
#else
    setenv(name, value.c_str(), 1);
#endif
}

void unset_env(const char* name) {
#ifdef _WIN32
    _putenv_s(name, "");
#else
    unsetenv(name);
#endif
}

// Runs init on a copy of `args`; the arguments it leaves behind go to `rest`.
bool init(std::vector<std::string> args, std::vector<std::string>* rest = nullptr,
          std::string* error = nullptr) {
    std::vector<char*> argv;
    for (std::string& a : args) argv.push_back(a.data());
    argv.push_back(nullptr);
    int argc = (int)args.size();
    std::string err;
    const bool ok = app::init_cpu_threads(&argc, argv.data(), &err);
    if (rest) rest->assign(argv.begin(), argv.begin() + argc);
    if (error) *error = err;
    return ok;
}

}  // namespace

int main() {
    check(app::parse_cpu_threads("0") == 0u, "0 is a count");
    check(app::parse_cpu_threads("12") == 12u, "12 parses");
    for (const char* bad : {"", "-1", "4x", " 4", "99999999999"})
        check(!app::parse_cpu_threads(bad), "not a count is refused");

    // A settings folder of our own, so the user's gui.conf is not read.
    const fs::path dir = fs::temp_directory_path() /
        ("cpu_threads_test_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directories(dir / "spirula-studio");
#ifdef _WIN32
    set_env("APPDATA", dir.string());
#else
    set_env("XDG_CONFIG_HOME", dir.string());
#endif
    unset_env("SS_CPU_THREADS");

    check(init({"spirula", "sfm"}) && spirula::cpu_thread_limit() == 0, "no setting: no limit");
    check(spirula::hardware_threads() == spirula::logical_processors(), "no limit: every processor");
    check(spirula::limit_threads(4096) == 4096, "no limit: an explicit count is kept");

    std::ofstream(dir / "spirula-studio" / "gui.conf") << "lang=en\ncpu_threads=2\n";
    unset_env("SS_CPU_THREADS");
    check(init({"spirula"}) && spirula::cpu_thread_limit() == 2, "gui.conf applies");
    const char* exported = std::getenv("SS_CPU_THREADS");
    check(exported && std::strcmp(exported, "2") == 0, "exported for child processes");
    check(spirula::limit_threads(16) == 2 && spirula::limit_threads(1) == 1, "explicit counts held to it");
    check(spirula::omp_threads() <= 2, "OpenMP team held to it");
    if (spirula::logical_processors() > 2) check(spirula::hardware_threads() == 2, "pools held to it");

    set_env("SS_CPU_THREADS", "3");
    check(init({"spirula"}) && spirula::cpu_thread_limit() == 3, "SS_CPU_THREADS beats gui.conf");

    std::vector<std::string> rest;
    check(init({"spirula", "--cpu-threads", "5", "sfm", "--threads", "7"}, &rest) &&
              spirula::cpu_thread_limit() == 5,
          "--cpu-threads beats SS_CPU_THREADS");
    check(rest == std::vector<std::string>{"spirula", "sfm", "--threads", "7"},
          "the flag leaves argv, a tool's own --threads stays");
    check(init({"spirula", "mesh", "--cpu-threads=0"}, &rest) && spirula::cpu_thread_limit() == 0 &&
              rest.size() == 2,
          "--cpu-threads=0 lifts the limit");

    std::string error;
    check(!init({"spirula", "--cpu-threads", "many"}, nullptr, &error) &&
              error.find("--cpu-threads") != std::string::npos,
          "a bad flag fails, naming it");
    check(!init({"spirula", "--cpu-threads"}, nullptr, &error), "a missing value fails");
    set_env("SS_CPU_THREADS", "x");
    check(!init({"spirula"}, nullptr, &error) && error.find("SS_CPU_THREADS") != std::string::npos,
          "a bad SS_CPU_THREADS fails, naming it");

    std::error_code ec;
    fs::remove_all(dir, ec);
    std::printf("%s\n", g_failures ? "FAILED" : "all passed");
    return g_failures ? 1 : 0;
}
