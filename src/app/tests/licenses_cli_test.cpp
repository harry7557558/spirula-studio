// `spirula --licenses` through the real binary: it prints the bundled libraries'
// and the downloadable models' licences, and no command asks for or records an
// acceptance. Scratch config directory, stdin from /dev/null.

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#ifndef _WIN32
#include <sys/wait.h>
#endif

namespace fs = std::filesystem;

namespace {

int g_failures = 0;

void check(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) g_failures++;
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

struct Run {
    int code = -1;
    std::string out;   // stdout and stderr together
};

fs::path g_root;

fs::path gui_conf() { return g_root / "config" / "spirula-studio" / "gui.conf"; }

void fresh() {
    std::error_code ec;
    fs::remove_all(g_root, ec);
    fs::create_directories(g_root / "config", ec);
    fs::create_directories(g_root / "cache", ec);
}

Run run(const std::string& args, const std::string& env_prefix = "") {
    const fs::path log = g_root / "out.txt";
    const std::string env = env_prefix.empty()
        ? "XDG_CONFIG_HOME='" + (g_root / "config").string() + "' XDG_CACHE_HOME='" +
              (g_root / "cache").string() + "'"
        : env_prefix;
    // From an empty directory of its own, so "nothing was written to the working
    // directory" is a fact about this run and not about wherever ctest started.
    fs::create_directories(g_root / "cwd");
    const std::string cmd = "cd '" + (g_root / "cwd").string() + "' && " + env + " '" +
                            SS_SPIRULA_EXE + "' " + args + " < /dev/null > '" +
                            log.string() + "' 2>&1";
    Run r;
    const int rc = std::system(cmd.c_str());
#ifndef _WIN32
    r.code = WIFEXITED(rc) ? WEXITSTATUS(rc) : -1;
#else
    r.code = rc;
#endif
    r.out = slurp(log);
    return r;
}

}  // namespace

int main() {
#ifdef _WIN32
    std::printf("SKIP (POSIX shell syntax)\n");
    return 0;
#else
    g_root = fs::temp_directory_path() / "spirula_licenses_cli_test";

    fresh();
    Run r = run("--lang en --licenses");
    check(r.code == 0, "--licenses exits 0");
    check(has(r.out, "AprilTag") && has(r.out, "ArUco (OpenCV)"), "the bundled libraries' notices");
    check(has(r.out, "\nZstandard\n") && has(r.out, "Copyright (c) Meta Platforms, Inc."),
          "Zstandard, with its copyright notice");
    check(has(r.out, "\nMbed TLS and TF-PSA-Crypto\n") && has(r.out, "Copyright The Mbed TLS Contributors."),
          "Mbed TLS and TF-PSA-Crypto, with their copyright notice");
    check(has(r.out, "\nGP-Log2 LUT generator (GoPro Labs)\n"), "the GoPro Labs curve's licence");
    check(has(r.out, "\nRoMa v2\n") && has(r.out, "Copyright (c) 2025 Johan Edstedt"),
          "the RoMa v2 port's licence");
    // FlexGlue is part of SfM, which a build may leave out.
    check(has(r.out, "\nFlexGlue\n") == (SS_EXPECT_FLEXGLUE != 0) &&
              has(r.out, "Copyright (c) 2026 Computer Vision and Geometry Lab") == (SS_EXPECT_FLEXGLUE != 0),
          "the FlexGlue port's licence, exactly when SfM is built");
    check(has(r.out, "\nlibnpy (npy.hpp)\n") && has(r.out, "Copyright 2017-2023 Leon Merten Lohse"),
          "npy.hpp's licence");
    const bool gui = SS_EXPECT_GUI != 0;
    check(has(r.out, "\nDear ImGui\n") == gui && has(r.out, "Omar Cornut") == gui,
          "Dear ImGui's licence, exactly when the GUI is built");
    check(has(r.out, "Source Sans 3 (interface font)") == gui &&
              has(r.out, "Source Code Pro (log font)") == gui &&
              has(r.out, "\nNoto Sans CJK (CJK fonts)\nCopyright 2014-2021 Adobe") == gui &&
              has(r.out, "SIL OPEN FONT LICENSE Version 1.1") == gui &&
              has(r.out, "(c) 2023 Adobe") == gui,
          "the three fonts' OFL texts, with Noto's copyright line, exactly when the GUI is built");
    for (const char* name : {"SAM 2.1 (Meta)", "Grounding DINO (IDEA Research)", "BiRefNet"})
        check(has(r.out, std::string("\n") + name + "\nhttps://github.com/"),
              std::string("a downloadable model's licence, with its link: ") + name);
    check(has(r.out, "Version 2.0, January 2004") && has(r.out, "Copyright (c) 2024 ZhengPeng") &&
              has(r.out, "Permission is hereby granted"),
          "the licences in full: Apache-2.0 and MIT");
    check(has(r.out, "Model weights Spirula can download") && !has(r.out, "accept-license"),
          "the models' heading, and no word of accepting them");
    check(std::all_of(r.out.begin(), r.out.end(), [](unsigned char c) { return c < 128; }),
          "English output is ASCII, the licences in their terminal spelling");
    check(!fs::exists(gui_conf()), "and nothing is recorded");

    // A SAM 2.1 checkpoint named on the command line is opened as it is: no question.
    fresh();
    r = run("sam segment --image x.png --text cat --model sam2.1_hiera_tiny_f16.ggml");
    check(!has(r.out, "accept") && !fs::exists(gui_conf()),
          "sam segment with a SAM 2.1 path: any failure is the file's, never a licence's");

    std::error_code ec;
    fs::remove_all(g_root, ec);
    std::printf("%s (%d failure%s)\n", g_failures ? "FAILED" : "PASSED", g_failures,
                g_failures == 1 ? "" : "s");
    return g_failures ? 1 : 0;
#endif
}
