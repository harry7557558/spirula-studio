#ifdef _WIN32
#include "app/gui/Subprocess.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cwchar>
#include <filesystem>
#include <fstream>
#include <string>
#include <string_view>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

namespace fs = std::filesystem;

namespace {

struct Scratch {
    fs::path original;
    fs::path root;

    ~Scratch() {
        std::error_code ec;
        fs::current_path(original, ec);
        fs::remove_all(fs::path(L"\\\\?\\" + root.native()), ec);
    }
};

bool check_lookup(const fs::path& root) {
    const auto id = std::to_string(GetCurrentProcessId());
    const auto name = "spirula-lookup-" + id + ".txt";
    std::ofstream(root / name) << "lookup fixture\n";
    const auto tools = root / L"tools with spaces";
    fs::create_directory(tools);
    std::ofstream(tools / "lookup-tool.exe") << "lookup fixture\n";
    const std::wstring path = L".;relative;;\"" + tools.native() + L"\"";
    if (_wputenv_s(L"PATH", path.c_str()) != 0) return false;
    const bool trusted = gui::command_exists("cmd.exe");
    const bool explicit_path = gui::command_exists(".\\" + name);
    const bool implicit_path = gui::command_exists(name);
    const bool quoted_path = gui::command_exists("lookup-tool");
    if (trusted && explicit_path && !implicit_path && quoted_path) return true;
    std::fprintf(stderr, "Lookup results: system=%d explicit=%d implicit=%d quoted=%d\n",
                 trusted, explicit_path, implicit_path, quoted_path);
    return false;
}

bool check_long_install(const fs::path& root, const fs::path& self) {
    auto dir = fs::path(L"\\\\?\\" + root.native());
    while (dir.native().size() <= MAX_PATH + 4) dir /= std::wstring(80, L'x');
    fs::create_directories(dir);
    const auto copy = dir / L"lookup-test.exe";
    fs::copy_file(self, copy);
    std::ofstream(dir / L"long-install-tool.exe") << "lookup fixture\n";

    wchar_t command[] = L"lookup-test --long-install";
    STARTUPINFOW startup{};
    startup.cb = sizeof startup;
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(copy.c_str(), command, nullptr, nullptr, FALSE, 0,
                        nullptr, nullptr, &startup, &process)) {
        std::fprintf(stderr, "Could not start long-path fixture: %lu\n", GetLastError());
        return false;
    }
    CloseHandle(process.hThread);
    DWORD code = 1;
    if (WaitForSingleObject(process.hProcess, 10000) == WAIT_OBJECT_0)
        GetExitCodeProcess(process.hProcess, &code);
    else
        TerminateProcess(process.hProcess, 1);
    CloseHandle(process.hProcess);
    if (code != 0) std::fputs("Lookup beside the long-path executable failed\n", stderr);
    return code == 0;
}

int probe_helper() {
    const auto* expected = _wgetenv(L"SS_TEST_LOOKUP_PATH");
    const auto* path = _wgetenv(L"PATH");
    const bool filtered = expected && path && std::wcscmp(expected, path) == 0;
    const bool skip_cwd = GetEnvironmentVariableW(L"NoDefaultCurrentDirectoryInExePath", nullptr, 0) > 0;
    std::ofstream result("helper-result.txt");
    result << filtered << ' ' << skip_cwd << '\n';
    result.close();
    return 1;  // The fixture video contains no frames.
}

bool check_launch(const fs::path& root, const fs::path& self, const std::string& spirula) {
    const auto tools = root / L"installed tools";
    fs::create_directory(tools);
    fs::copy_file(self, tools / L"lookup-probe.exe");
    const auto other_tools = root / L"tools;with spaces";
    fs::create_directory(other_tools);
    const auto inherited = L".;relative;;C:relative;\"" + tools.native() +
                           L"\";\"" + other_tools.native() + L"\";";
    if (_wputenv_s(L"PATH", inherited.c_str()) != 0 ||
        _wputenv_s(L"SS_TEST_LOOKUP_PATH", tools.c_str()) != 0 ||
        _wputenv_s(L"APPDATA", root.c_str()) != 0 ||
        _wputenv_s(L"LOCALAPPDATA", root.c_str()) != 0 ||
        _wputenv_s(L"NoDefaultCurrentDirectoryInExePath", L"") != 0) return false;

    std::ofstream("input.mp4") << "probe fixture\n";
    const int code = gui::run_process(
        {spirula, "sam", "extract", "input.mp4", "--360", "off", "--decoder", "ffmpeg",
         "--ffmpeg", "lookup-probe"}, "",
        [](const std::string& line) { std::puts(line.c_str()); }, std::atomic<bool>{false});
    bool filtered = false, skip_cwd = false;
    std::ifstream("helper-result.txt") >> filtered >> skip_cwd;
    if (code == 1 && filtered && skip_cwd) return true;
    std::fprintf(stderr, "Probe results: exit=%d filtered=%d skip_current_directory=%d\n",
                 code, filtered, skip_cwd);
    return false;
}

}  // namespace

int main(int argc, char** argv) {
    if (argc > 1 && std::string_view(argv[1]) == "-nostdin") return probe_helper();
    if (argc > 1 && std::string_view(argv[1]) == "--long-install")
        return gui::command_exists("long-install-tool") ? 0 : 1;

    const auto self = fs::absolute(fs::u8path(argv[0]));
    const auto root = fs::temp_directory_path() /
                      ("spirula tool lookup " + std::to_string(GetCurrentProcessId()));
    if (!fs::create_directory(root)) {
        std::fputs("Could not create lookup test directory\n", stderr);
        return 1;
    }
    const Scratch scratch{fs::current_path(), root};
    const auto spirula = argc > 1 ? fs::absolute(fs::u8path(argv[1])).u8string() : std::string();
    fs::current_path(root);
    const bool passed = spirula.empty() ? check_lookup(root) && check_long_install(root, self)
                                        : check_launch(root, self, spirula);
    return passed ? 0 : 1;
}
#endif
