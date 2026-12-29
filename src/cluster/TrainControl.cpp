#include "cluster/TrainControl.h"

#include "core/Env.h"

#include <charconv>
#include <cstring>
#include <stdexcept>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#else
#include <cerrno>
#include <climits>
#include <fcntl.h>
#include <poll.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace spirula::cluster {

TrainControl::TrainControl() {
    const char* text = spirula::env(kTrainControlEnv + 3);  // env adds SS_
    if (!text) return;

    std::uintptr_t value = 0;
    const char* end = text + std::strlen(text);
    const auto parsed = std::from_chars(text, end, value);
    if (parsed.ec != std::errc{} || parsed.ptr != end || value == 0)
        throw std::runtime_error("invalid SS_TRAIN_CONTROL handle");

#ifdef _WIN32
    HANDLE handle = reinterpret_cast<HANDLE>(value);
    const bool valid = GetFileType(handle) == FILE_TYPE_PIPE &&
                       SetHandleInformation(handle, HANDLE_FLAG_INHERIT, 0);
#else
    const int fd = value <= INT_MAX ? static_cast<int>(value) : -1;
    const int flags = fd >= 3 ? fcntl(fd, F_GETFL) : -1;
    struct stat info{};
    const bool valid = flags != -1 && (flags & O_ACCMODE) == O_RDONLY &&
                       fstat(fd, &info) == 0 && S_ISFIFO(info.st_mode) &&
                       fcntl(fd, F_SETFD, FD_CLOEXEC) == 0;
#endif
    if (!valid) throw std::runtime_error("SS_TRAIN_CONTROL needs an inherited pipe read end");
    read_end_ = value;
}

TrainControl::~TrainControl() { close_pipe(); }

void TrainControl::close_pipe() {
    if (!read_end_) return;
#ifdef _WIN32
    CloseHandle(reinterpret_cast<HANDLE>(read_end_));
#else
    close(static_cast<int>(read_end_));
#endif
    read_end_ = 0;
}

bool TrainControl::take_stop() {
    char byte = 0;
#ifdef _WIN32
    HANDLE handle = reinterpret_cast<HANDLE>(read_end_);
    DWORD available = 0, got = 0;
    if (PeekNamedPipe(handle, nullptr, 0, nullptr, &available, nullptr)) {
        if (!available) return false;
        if (!ReadFile(handle, &byte, 1, &got, nullptr) && GetLastError() != ERROR_BROKEN_PIPE)
            throw std::runtime_error("reading SS_TRAIN_CONTROL failed");
    } else if (GetLastError() != ERROR_BROKEN_PIPE) {
        throw std::runtime_error("polling SS_TRAIN_CONTROL failed");
    }
#else
    const int fd = static_cast<int>(read_end_);
    pollfd event{fd, POLLIN, 0};
    const int ready = poll(&event, 1, 0);
    if (ready == 0 || (ready < 0 && errno == EINTR)) return false;
    if (ready < 0 || !(event.revents & (POLLIN | POLLHUP)))
        throw std::runtime_error("polling SS_TRAIN_CONTROL failed");
    const auto got = read(fd, &byte, 1);
    if (got < 0) {
        if (errno == EINTR || errno == EAGAIN) return false;
        throw std::runtime_error("reading SS_TRAIN_CONTROL failed");
    }
#endif
    close_pipe();
    if (got && byte != kTrainStopByte)
        throw std::runtime_error("invalid SS_TRAIN_CONTROL command");
    return got != 0;
}

}  // namespace spirula::cluster
