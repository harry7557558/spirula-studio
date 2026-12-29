#pragma once

#include "core/Ascii.h"

#include <algorithm>
#include <stdexcept>
#include <string>
#include <string_view>

namespace spirula::portable_path {

inline void validate_component(std::string_view component) {
    if (component.empty() || component.back() == '.' || component.back() == ' ' ||
        std::any_of(component.begin(), component.end(), [](unsigned char c) {
            return c < 32 || c == 127 || std::string_view("<>:\"|?*").find(c) != std::string_view::npos;
        }))
        throw std::invalid_argument("unsafe path component");

    auto stem = component.substr(0, component.find('.'));
    while (!stem.empty() && stem.back() == ' ') stem.remove_suffix(1);
    // Test the short device stems without folding or allocating ordinary long file names.
    if (stem.size() > 7) return;
    const auto name = ascii_lower(std::string(stem));
    if (name == "con" || name == "prn" || name == "aux" || name == "nul" ||
        name == "conin$" || name == "conout$")
        throw std::invalid_argument("path names a Windows device");
    if (name.size() >= 4 && (name.compare(0, 3, "com") == 0 || name.compare(0, 3, "lpt") == 0)) {
        const auto digit = std::string_view(name).substr(3);
        if ((digit.size() == 1 && digit.front() >= '0' && digit.front() <= '9') ||
            digit == u8"¹" || digit == u8"²" || digit == u8"³")
            throw std::invalid_argument("path names a Windows device");
    }
}

// Manifests and file lists have one spelling. Reader inputs may use Windows
// separators or a './' prefix, but are checked before normalization.
template<class Component>
void scan(std::string_view path, bool canonical, Component component) {
    if (path.empty() || path.front() == '/' || path.front() == '\\' || !valid_utf8(path))
        throw std::invalid_argument("path must be relative UTF-8");
    for (;;) {
        const auto end = path.find_first_of("/\\");
        const auto part = path.substr(0, end);
        if (canonical && end != std::string_view::npos && path[end] == '\\')
            throw std::invalid_argument("paths must use slash separators");
        if (part != "." || canonical) {
            validate_component(part);
            component(part);
        }
        if (end == std::string_view::npos) break;
        path.remove_prefix(end + 1);
    }
}

}  // namespace spirula::portable_path
