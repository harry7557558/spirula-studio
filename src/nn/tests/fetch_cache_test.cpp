// The model cache (nn::ensure_file): a verified copy is reused, a stale one is
// fetched again, a download needs nobody's acceptance, and every route a file
// takes resolves the same mirror.
//
// Runs against a scratch config and cache directory, never the user's.

#include "app/gui/FetchSource.h"
#include "core/ModelMirror.h"
#include "core/SettingsPath.h"
#include "nn/core/Error.h"
#include "nn/io/Fetch.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <sstream>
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

std::string message_of(const std::function<void()>& fn) {
    try {
        fn();
    } catch (const nn::Error& e) {
        return e.what();
    }
    return "<did not throw>";
}

bool has(const std::string& hay, const std::string& needle) {
    return hay.find(needle) != std::string::npos;
}

std::string slurp(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

fs::path g_root;

// A fresh, empty config + cache for each case.
void reset_dirs() {
    std::error_code ec;
    fs::remove_all(g_root, ec);
    fs::create_directories(g_root / "config", ec);
    fs::create_directories(g_root / "cache", ec);
#ifdef _WIN32
    SS_SETENV("APPDATA", (g_root / "config").string().c_str());
    SS_SETENV("LOCALAPPDATA", (g_root / "cache").string().c_str());
#else
    SS_SETENV("XDG_CONFIG_HOME", (g_root / "config").string().c_str());
    SS_SETENV("XDG_CACHE_HOME", (g_root / "cache").string().c_str());
#endif
}

// A file that would download from nowhere, so a download shows up as a curl failure.
nn::FetchFile never_file() {
    nn::FetchFile f;
    f.file = "fetch-test.bin";
    f.url = "http://127.0.0.1:9/never-downloaded.bin";
    f.sha256 = "0000000000000000000000000000000000000000000000000000000000000000";
    f.bytes = 1;
    f.mirror = "http://127.0.0.1:9/never-mirrored.bin";   // the project mirror is a real host
    return f;
}

// A file Spirula downloads is fetched when it is needed: nothing is asked first,
// and nothing is written to gui.conf.
void test_download_not_gated() {
    reset_dirs();
    const nn::FetchFile f = never_file();
    const std::string m = message_of([&] { nn::ensure_file(f, "test"); });
    check(m != "<did not throw>" && has(m, "never-downloaded.bin") && has(m, "never-mirrored.bin"),
          "an absent file goes straight to the download, which fails on its own terms");
    check(!fs::exists(spirula::settings_path()), "and nothing is recorded in gui.conf");
}

void test_no_auto_fetch() {
    reset_dirs();
    nn::FetchFile f = never_file();
    f.mirror = nullptr;
    SS_SETENV("SS_NO_AUTO_FETCH", "1");   // the mirror is a real host; do not call it
    const std::string m = message_of([&] { nn::ensure_file(f, "test"); });
    SS_UNSETENV("SS_NO_AUTO_FETCH");
    check(has(m, "may not download"), "SS_NO_AUTO_FETCH refuses the download");
    check(has(m, "modelscope.cn"), "and the refusal names the project mirror");
    check(!nn::mirror_url(f).empty(), "default FetchFile keeps its project mirror");
}

// A cached file is hashed again only when its size or time moved since the
// last check; a stale one is still refetched.
void test_cached_checksums() {
    reset_dirs();
    nn::FetchFile f = never_file();
    f.mirror = nullptr;
    f.sha256 = "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad";
    const fs::path dst = nn::cached_path(f);
    fs::create_directories(dst.parent_path());
    { std::ofstream o(dst, std::ios::binary); o << "abc"; }
    check(nn::ensure_file(f, "test") == dst.string() &&
              has(slurp(dst.parent_path() / ".spirula-model-hashes"), f.sha256),
          "a verified cached file is recorded by size and time");
    const auto stamp = fs::last_write_time(dst);
    { std::ofstream o(dst, std::ios::binary); o << "abd"; }
    fs::last_write_time(dst, stamp);
    check(nn::ensure_file(f, "test") == dst.string(),
          "the same size and time are not read again");
    fs::last_write_time(dst, stamp + std::chrono::seconds(1));
    SS_SETENV("SS_NO_AUTO_FETCH", "1");
    const std::string m = message_of([&] { nn::ensure_file(f, "test"); });
    SS_UNSETENV("SS_NO_AUTO_FETCH");
    check(has(m, "may not download") && !fs::exists(dst),
          "a new time is hashed again, and the mismatch is dropped for a fresh download");
}

// Every route a download takes resolves its fallback through spirula::mirror_for.
void test_mirror_paths() {
    const nn::FetchFile f = never_file();
    check(spirula::mirror_for(f.file, f.mirror) == f.mirror && nn::mirror_url(f) == f.mirror,
          "mirror_for and nn::mirror_url agree: a file's own mirror");
    const gui::PendingDownload p = gui::pending_download(f);
    check(p.mirror == f.mirror && p.url == f.url && p.dest == nn::cached_path(f),
          "GUI download queue entry: the mirror and the cache path");
    nn::FetchFile own;
    own.file = "x.bin";
    own.url = "https://example.invalid/primary/x.bin";
    own.mirror = nullptr;
    check(has(gui::pending_download(own).mirror, "modelscope.cn"),
          "control: an ordinary file gets the project mirror");
}

void test_scratch_path() {
    const std::string a = spirula::scratch_path_for("/x/gui.conf");
    const std::string b = spirula::scratch_path_for("/x/gui.conf");
    check(a != b && a.rfind("/x/gui.conf", 0) == 0,
          "scratch_path_for: two writers never share a temporary name");
}

}  // namespace

int main() {
    g_root = fs::temp_directory_path() / "spirula_fetch_cache_test";
    try {
        test_download_not_gated();
        test_no_auto_fetch();
        test_cached_checksums();
        test_mirror_paths();
        test_scratch_path();
    } catch (const std::exception& e) {
        std::printf("FAIL exception: %s\n", e.what());
        return 1;
    }
    std::error_code ec;
    fs::remove_all(g_root, ec);
    std::printf("%s (%d failure%s)\n", g_failures ? "FAILED" : "PASSED", g_failures,
                g_failures == 1 ? "" : "s");
    return g_failures ? 1 : 0;
}
