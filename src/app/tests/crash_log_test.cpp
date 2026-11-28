// crash_log_test -- which function a crash report names for each stack frame
// (POSIX). A forked child arms the crash log and dies in a known way; the
// parent reads the report it left.

#include "app/CrashLog.h"

#include <csignal>
#include <cstdint>
#include <cstdio>
#include <exception>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <sys/resource.h>
#include <sys/wait.h>
#include <unistd.h>

#define SS_KEEP __attribute__((noinline, used, visibility("default")))

// Faulting on a first instruction needs a function with no prologue.
#if defined(__x86_64__) || (defined(__aarch64__) && defined(__clang__))
#define SS_ENTRY_FAULT 1
#endif

extern "C" {

// The call that never returns is its caller's last instruction, so the return
// address is the first byte of the function that follows.
[[noreturn]] SS_KEEP void crash_test_die() { std::terminate(); }
SS_KEEP void crash_test_tail() { crash_test_die(); }
// Through a pointer the compiler cannot see through, so the call is not this
// function's last instruction and its frame is named either way.
void (*volatile crash_test_call)() = crash_test_tail;
SS_KEEP int crash_test_outer(int v) {
    crash_test_call();
    return v * 3 + 1;
}

SS_KEEP void crash_test_segv() {
    int* volatile bad = reinterpret_cast<int*>(uintptr_t(8));
    *bad = 0;
}

#ifdef SS_ENTRY_FAULT
SS_KEEP int crash_test_before(int v) { return v + 7; }
// Faults where a stack overflow does: before the function has done anything.
__attribute__((naked, noinline, used, visibility("default"))) void crash_test_entry() {
#if defined(__aarch64__)
    __asm__("udf #0");
#else
    __asm__("ud2");
#endif
}
#endif

}  // extern "C"

namespace {

int g_fail = 0;

void expect(bool ok, const std::string& what) {
    if (ok) return;
    std::printf("FAIL: %s\n", what.c_str());
    g_fail++;
}

std::vector<std::string> g_lines;   // the last report's pc and stack, as written
std::string g_pc;                   // the name on its "pc:" line

std::string name_of(const std::string& line, size_t from) {
    const size_t gap = line.find("  ", from);
    return gap == std::string::npos ? "" : line.substr(gap + 2);
}

// The name on each "  #N module+0xOFF  name" line; "" where there is none.
std::vector<std::string> frame_names(const std::filesystem::path& log) {
    std::vector<std::string> names;
    g_lines.clear();
    g_pc.clear();
    std::ifstream in(log);
    for (std::string line; std::getline(in, line);) {
        const bool pc = line.rfind("pc:      ", 0) == 0;
        if (!pc && line.rfind("  #", 0) != 0) continue;
        g_lines.push_back(line);
        if (pc) g_pc = name_of(line, 9);
        else names.push_back(name_of(line, 3));
    }
    return names;
}

std::vector<std::string> crash(const char* mode, int expected_signal) {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() /
        ("crash-log-test-" + std::to_string(getpid()) + "-" + mode);
    fs::remove_all(dir);
    fs::create_directories(dir);

    const pid_t pid = fork();
    if (pid == 0) {
        const rlimit none{0, 0};
        setrlimit(RLIMIT_CORE, &none);
        if (!std::freopen("/dev/null", "w", stderr)) _exit(2);
        app::install_crash_log(dir.string());
        const std::string what = mode;
        if (what == "tail") crash_test_outer(1);
        if (what == "segv") crash_test_segv();
#ifdef SS_ENTRY_FAULT
        if (what == "entry") crash_test_entry();
#endif
        _exit(3);
    }
    int status = 0;
    waitpid(pid, &status, 0);
    expect(WIFSIGNALED(status) && WTERMSIG(status) == expected_signal,
           std::string(mode) + ": the child died of the expected signal");
    std::vector<std::string> names = frame_names(dir / "crash.log");
    expect(!names.empty(), std::string(mode) + ": a report with a stack was written");
    fs::remove_all(dir);
    return names;
}

void show() {
    for (const std::string& line : g_lines) std::printf("  %s\n", line.c_str());
}

// A caller whose last instruction is the call keeps its own name. False where
// the platform names none of this file's functions (an ELF executable that
// does not export its symbols): there is nothing to check then.
bool check_tail(const std::vector<std::string>& names) {
    size_t outer = 0;
    while (outer < names.size() && names[outer] != "crash_test_outer") outer++;
    if (outer == names.size()) return false;
    expect(outer > 0 && names[outer - 1] == "crash_test_tail",
           "tail: the frame under crash_test_outer is crash_test_tail");
    return true;
}

// A pc line that carries no name is the same no-symbols case as above.
bool pc_unnamed() {
    return g_pc.empty() && !g_lines.empty() && g_lines[0].rfind("pc:", 0) == 0;
}

// The interrupted instruction is reported, and named as itself.
bool check_segv(const std::vector<std::string>& names) {
    if (pc_unnamed()) return false;
    expect(g_pc == "crash_test_segv", "segv: the pc line names the faulting function");
    expect(names.size() > 2, "segv: the stack is still listed");
    return true;
}

#ifdef SS_ENTRY_FAULT
bool has(const std::vector<std::string>& names, const char* name) {
    for (const std::string& n : names)
        if (n == name) return true;
    return false;
}

bool check_entry(const std::vector<std::string>& names) {
    if (pc_unnamed()) return false;
    expect(g_pc == "crash_test_entry", "entry: a fault on a first instruction names its function");
    expect(!has(names, "crash_test_before"), "entry: no frame is named after the function before it");
    return true;
}
#endif

void run(const char* mode, int signal, bool (*check)(const std::vector<std::string>&)) {
    const int before = g_fail;
    const std::vector<std::string> names = crash(mode, signal);
    const bool checked = check(names);
    if (!checked)
        std::printf("skipped: %s (this build's reports carry no names for the test's functions)\n", mode);
    if (!checked || g_fail != before) show();
}

}  // namespace

int main() {
    run("tail", SIGABRT, check_tail);
    run("segv", SIGSEGV, check_segv);
#ifdef SS_ENTRY_FAULT
    run("entry", SIGILL, check_entry);
#endif
    std::printf(g_fail ? "crash_log_test: FAILED (%d)\n" : "crash_log_test: PASSED (%d)\n", g_fail);
    return g_fail ? 1 : 0;
}
