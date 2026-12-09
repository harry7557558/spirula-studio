#include "app/CpuThreads.h"

#include "core/Env.h"
#include "core/HardwareThreads.h"
#include "core/LicenseConsent.h"
#include "i18n/catalog/Cli.h"

#include <cstdlib>
#include <cstring>
#include <fstream>

namespace app {

namespace {

constexpr char kFlag[] = "--cpu-threads";
constexpr char kKey[] = "cpu_threads=";

}  // namespace

std::optional<unsigned> parse_cpu_threads(const char* text) {
    if (!text || !*text) return std::nullopt;
    unsigned long v = 0;
    for (const char* p = text; *p; ++p) {
        if (*p < '0' || *p > '9' || v > 1000000) return std::nullopt;
        v = v * 10 + (unsigned long)(*p - '0');
    }
    if (v > 1000000) return std::nullopt;
    return (unsigned)v;
}

unsigned saved_cpu_threads() {
    const std::string path = spirula::license::settings_path();
    if (path.empty()) return 0;
    std::ifstream in(path, std::ios::binary);
    unsigned n = 0;
    for (std::string s; std::getline(in, s);) {
        while (!s.empty() && (s.back() == '\r' || s.back() == '\n')) s.pop_back();
        if (s.rfind(kKey, 0) == 0)
            n = parse_cpu_threads(s.c_str() + sizeof kKey - 1).value_or(0);
    }
    return n;
}

void use_cpu_threads(unsigned n) {
    spirula::set_cpu_thread_limit(n);
    const std::string v = std::to_string(n);
#ifdef _WIN32
    _putenv_s("SS_CPU_THREADS", v.c_str());
#else
    setenv("SS_CPU_THREADS", v.c_str(), 1);
#endif
}

bool init_cpu_threads(int* argc, char** argv, std::string* error) {
    const char* flag = nullptr;
    int out = 1;
    for (int i = 1; i < *argc; i++) {
        const char* a = argv[i];
        if (std::strcmp(a, kFlag) == 0) {
            flag = i + 1 < *argc ? argv[++i] : "";
            continue;
        }
        if (std::strncmp(a, kFlag, sizeof kFlag - 1) == 0 && a[sizeof kFlag - 1] == '=') {
            flag = a + sizeof kFlag;
            continue;
        }
        argv[out++] = argv[i];
    }
    argv[out] = nullptr;
    *argc = out;

    const char* name = kFlag;
    const char* text = flag;
    if (!text && (text = spirula::env("CPU_THREADS"))) name = "SS_CPU_THREADS";
    unsigned n = 0;
    if (text) {
        const std::optional<unsigned> v = parse_cpu_threads(text);
        if (!v) {
            if (error)
                *error = spirula::i18n::format(spirula::i18n::msg::cli::err_cpu_threads, {name, text});
            return false;
        }
        n = *v;
    } else {
        n = saved_cpu_threads();
    }
    use_cpu_threads(n);
    return true;
}

}  // namespace app
