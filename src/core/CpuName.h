#pragma once

#include <string>

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#elif defined(__APPLE__)
#include <sys/sysctl.h>
#elif defined(__linux__)
#include <fstream>
#endif

namespace spirula {

#if defined(_WIN32)
namespace detail {
inline std::string windows_utf8(const wchar_t* text) {
    const int size = WideCharToMultiByte(CP_UTF8, 0, text, -1, nullptr, 0, nullptr, nullptr);
    if (size <= 1) return {};
    std::string result(size, '\0');
    if (!WideCharToMultiByte(CP_UTF8, 0, text, -1, result.data(), size, nullptr, nullptr)) return {};
    result.pop_back();
    return result;
}
}  // namespace detail
#endif

// The platform's CPU brand string, or empty when unavailable. Queried once.
inline const std::string& cpu_name() {
    static const std::string name = []() -> std::string {
#if defined(_WIN32)
        wchar_t buf[256]{};
        DWORD bytes = sizeof buf;
        if (RegGetValueW(HKEY_LOCAL_MACHINE, L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0",
                         L"ProcessorNameString", RRF_RT_REG_SZ, nullptr, buf, &bytes) == ERROR_SUCCESS)
            return detail::windows_utf8(buf);
#elif defined(__APPLE__)
        char buf[256]{};
        size_t bytes = sizeof buf;
        if (sysctlbyname("machdep.cpu.brand_string", buf, &bytes, nullptr, 0) == 0) return buf;
#elif defined(__linux__)
        std::ifstream info("/proc/cpuinfo");
        for (std::string line; std::getline(info, line);) {
            if (line.compare(0, 10, "model name") != 0) continue;
            const auto colon = line.find(':');
            if (colon == std::string::npos) continue;
            const auto start = line.find_first_not_of(" \t\r", colon + 1);
            if (start != std::string::npos) return line.substr(start, line.find_last_not_of(" \t\r") - start + 1);
        }
#endif
        return {};
    }();
    return name;
}

}  // namespace spirula
