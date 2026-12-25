#include "app/gui/Subprocess.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

namespace fs = std::filesystem;

int main() {
    const auto original = fs::current_path();
    const auto id = std::to_string(GetCurrentProcessId());
    const auto root = fs::temp_directory_path() / ("spirula tool lookup " + id);
    if (!fs::create_directory(root)) {
        std::fputs("Could not create lookup test directory\n", stderr);
        return 1;
    }

    // Check lookup only. The fixture is plain text and nothing is launched.
    const auto name = "spirula-lookup-" + id + ".txt";
    std::ofstream(root / name) << "lookup fixture\n";
    fs::current_path(root);
    _putenv_s("PATH", "");
    const bool trusted = gui::command_exists("cmd.exe");
    const bool explicit_path = gui::command_exists(".\\" + name);
    const bool implicit_path = gui::command_exists(name);
    fs::current_path(original);
    fs::remove_all(root);

    if (trusted && explicit_path && !implicit_path) return 0;
    std::fprintf(stderr, "Unexpected lookup results: system=%d explicit=%d implicit=%d\n",
                 trusted, explicit_path, implicit_path);
    return 1;
}
