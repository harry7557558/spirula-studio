// core/SettingsPath must find the gui.conf the GUI writes, i.e. the path
// app::config_dir() gives it -- two copies of that logic, pinned equal here --
// and must fail closed where app::config_dir() falls back to ".".

#include "app/AppPaths.h"
#include "core/ModelWeights.h"
#include "core/SettingsPath.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

#ifdef _WIN32
#define SS_SETENV(k, v) _putenv_s(k, v)
#define SS_UNSETENV(k) _putenv_s(k, "")
#else
#include <unistd.h>
#define SS_SETENV(k, v) setenv(k, v, 1)
#define SS_UNSETENV(k) unsetenv(k)
#endif

namespace fs = std::filesystem;

namespace {

int g_failures = 0;

void check(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) g_failures++;
}

void same(const char* what) {
    const std::string a = (fs::path(app::config_dir()) / "gui.conf").string();
    const std::string b = spirula::settings_path();
    check(a == b, std::string("same path: ") + what + (a == b ? "" : "  app=" + a + "  core=" + b));
}

#ifdef _WIN32
const char* kConfigVar = "APPDATA";
#else
const char* kConfigVar = "XDG_CONFIG_HOME";
#endif

}  // namespace

int main() {
    const fs::path root = fs::temp_directory_path() / "spirula_settings_path_test";
    std::error_code ec;
    fs::remove_all(root, ec);

    fs::create_directories(root / "x");
    SS_SETENV(kConfigVar, (root / "x").string().c_str());
    same("config home set, nothing under it");

    fs::remove_all(root, ec);
    fs::create_directories(root / "x" / "spirulae-splat");
    same("only the pre-rename spirulae-splat/ exists (adopted)");

    fs::create_directories(root / "x" / "spirula-studio");
    same("both exist (the new name wins)");

#ifndef _WIN32
    SS_UNSETENV(kConfigVar);
    fs::create_directories(root / "h");
    SS_SETENV("HOME", (root / "h").string().c_str());
    same("only HOME set (~/.config)");

    SS_SETENV(kConfigVar, "");
    same("config home set but empty");

    // Fail closed: nothing to anchor the file to.
    SS_UNSETENV(kConfigVar);
    SS_UNSETENV("HOME");
    fs::create_directories(root / "cwd");
    fs::current_path(root / "cwd");
    namespace w = spirula::weights;
    check(spirula::settings_path().empty(), "no config home and no HOME: no settings path");
    check(w::remembered_all().empty(), "...so no weights file is remembered");
    check(!w::remember("moge2-vitb", "/x/moge2-vitb.pt"), "...and remember() refuses");
    check(fs::is_empty(root / "cwd"), "...and nothing was written to the working directory");
    // A gui.conf lying in the working directory is not the user's either.
    fs::create_directories(root / "cwd" / "spirula-studio");
    { FILE* f = std::fopen("spirula-studio/gui.conf", "w"); std::fputs("model_weights.moge2-vitb=/x.pt\n", f); std::fclose(f); }
    check(w::remembered("moge2-vitb").empty(), "a gui.conf in the working directory is not read");
    fs::current_path("/");
#endif
    fs::remove_all(root, ec);
    std::printf("%s (%d failure%s)\n", g_failures ? "FAILED" : "PASSED", g_failures,
                g_failures == 1 ? "" : "s");
    return g_failures ? 1 : 0;
}
