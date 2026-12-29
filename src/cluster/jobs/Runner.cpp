#include "cluster/jobs/Jobs.h"
#include "cluster/jobs/TaskFields.h"

#include "app/gui/Subprocess.h"
#include "cluster/TrainControl.h"
#include "cluster/store/ManifestPaths.h"
#include "core/Sha256.h"

#include <algorithm>
#include <array>
#include <exception>
#include <fstream>
#include <stdexcept>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <unistd.h>
#endif

namespace spirula::cluster {
namespace {
namespace fs = std::filesystem;

class StopPipe {
public:
    StopPipe() {
#ifdef _WIN32
        if (!CreatePipe(&read_, &write_, nullptr, 64)) throw std::runtime_error("cannot create stop pipe");
#else
        int fds[2];
#if defined(__linux__)
        if (::pipe2(fds, O_CLOEXEC) != 0) throw std::runtime_error("cannot create stop pipe");
#else
        if (::pipe(fds) != 0) throw std::runtime_error("cannot create stop pipe");
#endif
        read_ = fds[0]; write_ = fds[1];
        if (read_ < 3) {
            const int duplicate = fcntl(read_, F_DUPFD_CLOEXEC, 3);
            if (duplicate < 0) { close(read_); close(write_); throw std::runtime_error("cannot reserve stop pipe"); }
            close(read_); read_ = duplicate;
        }
        if (fcntl(read_, F_SETFD, FD_CLOEXEC) != 0 || fcntl(write_, F_SETFD, FD_CLOEXEC) != 0) {
            close(read_); close(write_); throw std::runtime_error("cannot isolate stop pipe");
        }
#endif
    }
    StopPipe(const StopPipe&) = delete;
    StopPipe& operator=(const StopPipe&) = delete;
    ~StopPipe() {
#ifdef _WIN32
        CloseHandle(read_); CloseHandle(write_);
#else
        close(read_); close(write_);
#endif
    }
    gui::ChildFile child_file() const {
#ifdef _WIN32
        return {kTrainControlEnv, reinterpret_cast<std::uintptr_t>(read_)};
#else
        return {kTrainControlEnv, static_cast<std::uintptr_t>(read_)};
#endif
    }
    bool request_stop() const {
        const char byte = kTrainStopByte;
        // The parent keeps its read end until run_process returns. One byte into
        // this otherwise empty pipe cannot block or race a closed reader/SIGPIPE.
#ifdef _WIN32
        DWORD written = 0;
        return WriteFile(write_, &byte, 1, &written, nullptr) && written == 1;
#else
        ssize_t n;
        do { n = write(write_, &byte, 1); } while (n < 0 && errno == EINTR);
        return n == 1;
#endif
    }
private:
#ifdef _WIN32
    HANDLE read_ = nullptr, write_ = nullptr;
#else
    int read_ = -1, write_ = -1;
#endif
};

bool native_binary(const fs::path& path) {
    // Do not let POSIX Subprocess's ENOEXEC compatibility path invoke a shell.
    // The locally configured executable (not a task option) must be a native binary.
    std::array<unsigned char, 4> magic{};
    std::ifstream in(path, std::ios::binary);
    if (!in.read(reinterpret_cast<char*>(magic.data()), static_cast<std::streamsize>(magic.size()))) return false;
#ifdef _WIN32
    return magic[0] == 'M' && magic[1] == 'Z' && _wcsicmp(path.extension().c_str(), L".exe") == 0;
#elif defined(__APPLE__)
    constexpr std::array<unsigned char, 4> signatures[] = {
        {0xfe, 0xed, 0xfa, 0xce}, {0xce, 0xfa, 0xed, 0xfe},
        {0xfe, 0xed, 0xfa, 0xcf}, {0xcf, 0xfa, 0xed, 0xfe},
        {0xca, 0xfe, 0xba, 0xbe}, {0xbe, 0xba, 0xfe, 0xca},
        {0xca, 0xfe, 0xba, 0xbf}, {0xbf, 0xba, 0xfe, 0xca}
    };
    return std::find(std::begin(signatures), std::end(signatures), magic) != std::end(signatures);
#else
    return magic == std::array<unsigned char, 4>{0x7f, 'E', 'L', 'F'};
#endif
}

} // namespace

ChildExit run_task_child(const TaskSpec& task, std::string_view manifest_bytes, const fs::path& attempt_dir,
                         const LocalArgv& local_argv, const std::atomic<bool>& stop, const JobClock& now,
                         std::optional<JobTime> deadline,
                         const std::function<void(const std::string&)>& on_line, std::uintptr_t lease) {
    encode_task(task);
    if (manifest_bytes.size() != task.manifest.size || manifest_bytes.size() > 64 * 1024 * 1024)
        throw std::invalid_argument("task manifest size mismatch");
    Sha256 sha;
    sha.update(reinterpret_cast<const std::uint8_t*>(manifest_bytes.data()), manifest_bytes.size());
    if (sha.hex() != task.manifest.sha256) throw std::invalid_argument("task manifest hash mismatch");
    ManifestPaths paths(decode_manifest(manifest_bytes));
    if (deadline && now() >= *deadline) return {Outcome::InfrastructureError, gui::kCancelled};
    ChildPaths child;
    child.inputs = resolve_path(attempt_dir, "inputs");
    child.outputs = resolve_path(attempt_dir, "outputs");
    fs::create_directories(child.inputs);
    fs::create_directories(child.outputs);
    child.input = [&](std::string_view base, std::string_view ref) {
        return paths.resolve_reference(child.inputs, base, ref);
    };
    jobs_detail::validate_settings(task, [&](std::string_view path) { child.input({}, path); });
    auto argv = local_argv(task, child);
    if (argv.empty() || std::any_of(argv.begin(), argv.end(), [](const auto& arg) {
        return arg.find('\0') != std::string::npos;
    })) throw std::invalid_argument("invalid local task argv");
    const fs::path executable(argv.front());
    if (!executable.is_absolute() || !fs::is_regular_file(executable) || !native_binary(executable))
        return {Outcome::InfrastructureError, gui::kSpawnFailed};

    const StopPipe pipe;
    auto file = pipe.child_file();
    file.lease = lease;
    std::atomic<bool> kill{false};
    std::optional<JobTime> stop_at;
    std::exception_ptr callback_error;
    const auto poll = [&] {
        if (kill.load()) return;
        try {
            const auto time = now();
            if (!stop_at && (stop.load() || (deadline && time >= *deadline))) {
                stop_at = time + kStopGrace;
                if (!pipe.request_stop()) kill.store(true);
            }
            if (stop_at && time >= *stop_at) kill.store(true);
        } catch (...) { callback_error = std::current_exception(); kill.store(true); }
    };
    const auto line = [&](const std::string& text) {
        if (!on_line || callback_error) return;
        try { on_line(text); }
        catch (...) { callback_error = std::current_exception(); kill.store(true); }
    };
    const int rc = gui::run_process(argv, child.outputs.string(), line, kill, poll, &file);
    if (callback_error) std::rethrow_exception(callback_error);
    if (rc == 130) return {Outcome::Stopped, rc};
    // A child that did not signal the clean-save convention after our stop request
    // cannot publish an apparently successful result.
    if (rc < 0 || stop_at) return {Outcome::InfrastructureError, rc};
    return {rc == 0 ? Outcome::Completed : Outcome::WorkError, rc};
}

} // namespace spirula::cluster
