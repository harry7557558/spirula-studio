// Commands, options and extra words the real binary does not know: each is named in an
// error and exits nonzero, and none is ignored or opens the window. No display is
// offered, so a window that did try to open would fail with another message.
// Only the commands this build's --help lists are tried.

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
fs::path g_root;

struct Run {
    int code = -1;
    std::string out;   // stdout and stderr together
};

Run run(const std::string& args) {
    const std::string root = g_root.string();
    const std::string cmd = "cd '" + root + "/cwd' && env -u DISPLAY -u WAYLAND_DISPLAY XDG_CONFIG_HOME='" +
                            root + "/config' XDG_CACHE_HOME='" + root + "/cache' XDG_DATA_HOME='" + root +
                            "/data' '" + SS_SPIRULA_EXE + "' --lang en " + args + " < /dev/null > '" +
                            root + "/out.txt' 2>&1";
    Run r;
    const int rc = std::system(cmd.c_str());
#ifndef _WIN32
    r.code = WIFEXITED(rc) ? WEXITSTATUS(rc) : -1;
#else
    r.code = rc;
#endif
    std::ifstream in(g_root / "out.txt", std::ios::binary);
    std::stringstream ss;
    ss << in.rdbuf();
    r.out = ss.str();
    return r;
}

void check(bool ok, const std::string& args, const Run& r) {
    std::printf("%s spirula %s\n", ok ? "ok  " : "FAIL", args.c_str());
    if (ok) return;
    g_failures++;
    std::printf("     exit %d: %s\n", r.code, r.out.substr(0, 400).c_str());
}

struct Case {
    const char* args;
    const char* says;   // on the first line, where it is seen
};

const Case kRefused[] = {
#if SS_EXPECT_GUI
    {"trian --data ds", "'trian' is not a command"},
    {"/no/such/scene.ply", "'/no/such/scene.ply' is not a command, nor an existing file"},
#else
    {"trian --data ds", "unknown command 'trian'"},
    {"/no/such/scene.ply", "unknown command '/no/such/scene.ply'"},
#endif
    {"--bogus", "option: --bogus"},
    {"--licenses extra", "argument: extra"},
    {"--version extra", "argument: extra"},
    {"help trian", "unknown command 'trian'"},
    {"gui --bogus", "option: --bogus"},
    {"gui ds nofile.ply", "no such file or folder: nofile.ply"},
    {"render --bogus", "--bogus"},
    {"export-bg --bogus", "option: --bogus"},
    {"export-bg a b c", "argument: c"},
    {"export a b --bogus", "option: --bogus"},
    {"export a b --y-up maybe", "argument: --y-up maybe"},
    {"train bogus", "unknown preset 'bogus'"},
    {"train --bogus 1", "unknown flag: --bogus"},
    {"mesh ds quiet", "unexpected argument: quiet"},
    {"mesh ds --bogus", "unknown flag: --bogus"},
    {"dense ds --bogus", "unknown dense option: --bogus"},
    {"dense -x", "unknown dense option: -x"},
    {"encode --probe --bogus", "option: --bogus"},
    {"encode --codec h266", "argument: --codec h266"},
    {"encode extra", "argument: extra"},
    {"marker bogus ds", "unknown command 'bogus'"},
    {"marker detect ds extra", "argument: extra"},
    {"marker detect ds --bogus", "option: --bogus"},
    {"e57 a.e57 ds extra", "argument: extra"},
    {"e57 --bogus", "option: --bogus"},
    {"lidar --bogus", "option: --bogus"},
    {"lidar --cloud", "--cloud needs a value"},
    {"lidar ds extra", "argument: extra"},
    {"lidar --info a.ply extra", "argument: extra"},
    {"lidar --extract a.e57 ds --bogus", "option: --bogus"},
    {"lidar --extract a.e57 ds sub extra", "argument: extra"},
    {"lidar --render-anchors ds a.e57 --bogus", "option: --bogus"},
    {"rosbag --bogus", "option: --bogus"},
    {"partition spilt ds", "'spilt' is not a command"},
    {"partition split ds extra", "argument: extra"},
    {"partition merge ds --bogus", "option: --bogus"},
    {"weights bogus", "unknown command 'bogus'"},
    {"weights list extra", "argument: extra"},
    {"weights list --bogus", "option: --bogus"},
    {"geometry ds extra", "argument: extra"},
    {"geometry ds --bogus", "option: --bogus"},
    {"geometry ds --depth-units furlong", "argument: --depth-units furlong"},
    {"sam bogus", "unknown command 'bogus'"},
    {"sam devices --text cat", "sam devices does not take --text"},
    {"sam mask ds --text cat", "sam mask does not take --text"},
    {"sam mask ds extra", "argument: extra"},
    {"sam segment --bogus", "option: --bogus"},
    {"sam track --mask-mode bogus", "argument: --mask-mode bogus"},
    {"sam extract a.mp4 --bogus", "option: --bogus"},
    {"sam extract a.mp4 --mask-keep bogus", "argument: --mask-keep bogus"},
    {"sfm bogus", "unknown command 'bogus'"},
    {"sfm auto ds -o ws --bogus", "unknown option --bogus"},
    // A folder of that name, not the --features flag.
    {"sfm auto features", "--output WORKSPACE is required"},
    {"sfm ba a b --solver bogus", "unknown --solver 'bogus'"},
    {"sfm ba a b --bogus", "unknown option --bogus"},
};

const char* const kHelp[] = {"--help", "gui --help", "help train", "export-bg --help", "marker detect --help",
                             "sam mask --help", "sam extract --help"};

}  // namespace

int main() {
#ifdef _WIN32
    std::printf("SKIP (POSIX shell syntax)\n");
    return 0;
#else
    g_root = fs::temp_directory_path() / "spirula_cli_arguments_test";
    std::error_code ec;
    fs::remove_all(g_root, ec);
    fs::create_directories(g_root / "cwd" / "ds");

    const std::string help = run("--help").out;
    // One line per command, indented by two.
    auto built = [&](const std::string& args) {
        const std::string word = args.substr(0, args.find(' '));
        const std::string name = word == "help" ? args.substr(5) : word;
        return name[0] == '-' || name[0] == '/' || name == "trian" ||
               help.find("\n  " + name + " ") != std::string::npos;
    };
    int skipped = 0;
    for (const Case& c : kRefused) {
        if (!built(c.args)) {
            skipped++;
            continue;
        }
        const Run r = run(c.args);
        const std::string first = r.out.substr(0, r.out.find('\n'));
        check(r.code > 0 && r.code < 128 && first.find(c.says) != std::string::npos, c.args, r);
    }
    for (const char* args : kHelp) {
        if (!built(args)) {
            skipped++;
            continue;
        }
        const Run r = run(args);
        check(r.code == 0 && !r.out.empty(), args, r);
    }

    fs::remove_all(g_root, ec);
    std::printf("%s (%d failure%s, %d not in this build)\n", g_failures ? "FAILED" : "PASSED", g_failures,
                g_failures == 1 ? "" : "s", skipped);
    return g_failures ? 1 : 0;
#endif
}
