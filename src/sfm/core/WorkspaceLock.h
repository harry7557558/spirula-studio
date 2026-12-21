#pragma once

#include <charconv>
#include <string_view>

#include "core/Env.h"
#include "core/FileLock.h"
#include "i18n/catalog/Sfm.h"
#include "sfm/core/Resume.h"

#ifndef _WIN32
#include <cstdio>
#include <ftw.h>
#endif

namespace sfm::resume {

inline constexpr char kInheritedLockEnv[] = "SS_SFM_WORKSPACE_LOCK_FD";
inline std::uintptr_t inherited_workspace_lock() {
    const char* text = spirula::env(kInheritedLockEnv + 3);
    if (!text) return spirula::FileLock::no_handle;
    const std::string_view value(text);
    std::uintptr_t handle = 0;
    const auto end = value.data() + value.size();
    const auto result = std::from_chars(value.data(), end, handle);
    return result.ec == std::errc{} && result.ptr == end ? handle : spirula::FileLock::no_handle;
}

class WorkspaceLockError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};

class WorkspaceLock {
public:
    explicit WorkspaceLock(const std::string& workspace,
                           std::uintptr_t inherited = spirula::FileLock::no_handle) try
        : _workspace(workspace), _dir(std::filesystem::path(workspace) / kDir),
          _lock(create_lock_path(_dir), inherited) {}
    catch (const spirula::FileLock::Busy&) {
        throw WorkspaceLockError(spirula::i18n::format(
            spirula::i18n::msg::sfm::run_workspace_busy, {workspace}));
    } catch (const std::runtime_error&) {
        throw WorkspaceLockError(spirula::i18n::format(
            spirula::i18n::msg::sfm::run_workspace_lock_failed, {workspace}));
    }

    const std::string& workspace() const { return _workspace; }
    const std::filesystem::path& directory() const { return _dir; }
    std::uintptr_t native_handle() const { return _lock.native_handle(); }

    // Unlinking the lock would let another POSIX process lock a new inode.
    std::error_code clear() const {
        std::error_code ec;
        for (std::filesystem::directory_iterator it(_dir, ec), end;
             !ec && it != end; it.increment(ec)) {
            if (it->path().filename() == kRunLock) continue;
#ifdef _WIN32
            std::filesystem::remove_all(it->path(), ec);
#else
            // Avoid libtorch's incompatible std::filesystem::remove_all.
            if (::nftw(it->path().c_str(),
                       [](const char* path, const struct stat*, int, struct FTW*) {
                           return std::remove(path);
                       }, 16, FTW_DEPTH | FTW_PHYS) != 0)
                ec = std::error_code(errno, std::generic_category());
#endif
            if (ec) break;
        }
        return ec;
    }

private:
    static std::filesystem::path create_lock_path(const std::filesystem::path& dir) {
        std::filesystem::create_directories(dir);
#ifdef _WIN32
        const DWORD attrs = GetFileAttributesW(dir.c_str());
        if (attrs == INVALID_FILE_ATTRIBUTES || (attrs & FILE_ATTRIBUTE_REPARSE_POINT))
#else
        if (std::filesystem::is_symlink(dir))
#endif
            throw std::runtime_error("resume directory is inaccessible or redirected");
        return dir / kRunLock;
    }

    std::string _workspace;
    std::filesystem::path _dir;
    spirula::FileLock _lock;
};

}  // namespace sfm::resume
