#include "core/SettingsPath.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <random>

namespace fs = std::filesystem;

namespace spirula {
namespace {

std::string env_or_empty(const char* name) {
    const char* v = std::getenv(name);
    return v && *v ? v : "";
}

}  // namespace

std::string scratch_path_for(const std::string& path) {
    static std::atomic<unsigned> counter{0};
    std::random_device rd;
    char tag[40];
    std::snprintf(tag, sizeof tag, ".%08x%08x.%u.tmp", rd(), rd(), counter.fetch_add(1));
    return path + tag;
}

std::string settings_path() {
#ifdef _WIN32
    fs::path dir = env_or_empty("APPDATA");
#else
    fs::path dir = env_or_empty("XDG_CONFIG_HOME");
    if (dir.empty()) {
        const std::string home = env_or_empty("HOME");
        if (!home.empty()) dir = fs::path(home) / ".config";
    }
#endif
    if (dir.empty()) return std::string();
    // An existing spirulae-splat/ from before the rename is adopted where it is.
    std::error_code ec;
    fs::path app = dir / "spirula-studio";
    if (!fs::exists(app, ec) && fs::is_directory(dir / "spirulae-splat", ec))
        app = dir / "spirulae-splat";
    return (app / "gui.conf").string();
}

}  // namespace spirula
