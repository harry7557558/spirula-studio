#pragma once

#include <cerrno>
#include <climits>
#include <cstdint>
#include <filesystem>
#include <stdexcept>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace spirula {

class FileLock {
public:
    struct Busy : std::runtime_error {
        using std::runtime_error::runtime_error;
    };

    enum class Mode { Create, ExistingReadOnly };
    static constexpr std::uintptr_t no_handle = UINTPTR_MAX;
    explicit FileLock(const std::filesystem::path& file, std::uintptr_t inherited = no_handle,
                      Mode mode = Mode::Create) {
        if (inherited != no_handle && adopt(file, inherited)) return;
        const bool existing = mode == Mode::ExistingReadOnly;
#ifdef _WIN32
        handle_ = CreateFileW(file.c_str(), existing ? GENERIC_READ : GENERIC_READ | GENERIC_WRITE,
                              0, nullptr, existing ? OPEN_EXISTING : OPEN_ALWAYS,
                              FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (handle_ == INVALID_HANDLE_VALUE && GetLastError() == ERROR_SHARING_VIOLATION)
            throw Busy("cannot acquire exclusive run lock: " + file.string());
        if (handle_ == INVALID_HANDLE_VALUE)
            throw std::runtime_error("cannot acquire exclusive run lock: " + file.string());
        BY_HANDLE_FILE_INFORMATION info{};
        if (!GetFileInformationByHandle(handle_, &info) ||
            (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY))) {
            CloseHandle(handle_);
            throw std::runtime_error("run lock is inaccessible or redirected: " + file.string());
        }
#else
        handle_ = ::open(file.c_str(), (existing ? O_RDONLY : O_CREAT | O_RDWR) | O_CLOEXEC | O_NOFOLLOW, 0666);
        if (handle_ < 0) throw std::runtime_error("cannot open run lock: " + file.string());
        if (flock(handle_, LOCK_EX | LOCK_NB) != 0) {
            const int error = errno;
            ::close(handle_); handle_ = -1;
            if (error == EWOULDBLOCK)
                throw Busy("cannot acquire exclusive run lock: " + file.string());
            throw std::runtime_error("cannot acquire exclusive run lock: " + file.string());
        }
#endif
    }
    ~FileLock() {
#ifdef _WIN32
        if (handle_ != INVALID_HANDLE_VALUE) CloseHandle(handle_);
#else
        if (handle_ >= 0) ::close(handle_);
#endif
    }
    FileLock(const FileLock&) = delete;
    FileLock& operator=(const FileLock&) = delete;
    std::uintptr_t native_handle() const {
#ifdef _WIN32
        return reinterpret_cast<std::uintptr_t>(handle_);
#else
        return static_cast<std::uintptr_t>(handle_);
#endif
    }

private:
    bool adopt(const std::filesystem::path& file, std::uintptr_t value) {
#ifdef _WIN32
        const HANDLE candidate = reinterpret_cast<HANDLE>(value);
        BY_HANDLE_FILE_INFORMATION got{}, expected{};
        if (!GetFileInformationByHandle(candidate, &got) ||
            (got.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) ||
            !SetHandleInformation(candidate, HANDLE_FLAG_INHERIT, 0)) return false;
        constexpr DWORD share_all = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
        const HANDLE probe = CreateFileW(file.c_str(), 0, share_all, nullptr, OPEN_EXISTING,
                                        FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (probe == INVALID_HANDLE_VALUE) return false;
        const bool same = GetFileInformationByHandle(probe, &expected) &&
            got.dwVolumeSerialNumber == expected.dwVolumeSerialNumber &&
            got.nFileIndexHigh == expected.nFileIndexHigh && got.nFileIndexLow == expected.nFileIndexLow;
        CloseHandle(probe);
        // A metadata-only handle does not prevent a competing exclusive open.
        char byte;
        DWORD read;
        if (!same || !ReadFile(candidate, &byte, 1, &read, nullptr)) return false;
        const HANDLE reader = CreateFileW(file.c_str(), GENERIC_READ, share_all, nullptr,
                                         OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        if (reader != INVALID_HANDLE_VALUE) {
            CloseHandle(reader);
            return false;
        }
        if (GetLastError() != ERROR_SHARING_VIOLATION) return false;
#else
        if (value > INT_MAX) return false;
        const int candidate = static_cast<int>(value);
        struct stat got{}, expected{};
        if (fstat(candidate, &got) != 0 || !S_ISREG(got.st_mode) ||
            fcntl(candidate, F_SETFD, FD_CLOEXEC) != 0 ||
            lstat(file.c_str(), &expected) != 0 || got.st_ino != expected.st_ino ||
            got.st_dev != expected.st_dev ||
            flock(candidate, LOCK_EX | LOCK_NB) != 0) return false;
#endif
        handle_ = candidate;
        return true;
    }
#ifdef _WIN32
    HANDLE handle_ = INVALID_HANDLE_VALUE;
#else
    int handle_ = -1;
#endif
};

}  // namespace spirula
