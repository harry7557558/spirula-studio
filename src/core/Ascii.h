// Locale-independent handling of text and file names from other systems.
// Also compiled into the wasm viewer: standard headers only.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>

namespace spirula {

inline char ascii_lower(char c) {
    return c >= 'A' && c <= 'Z' ? static_cast<char>(c + ('a' - 'A')) : c;
}

inline std::string ascii_lower(std::string s) {
    for (char& c : s) c = ascii_lower(c);
    return s;
}

// The text without a leading UTF-8 byte order mark.
inline std::string_view skip_bom(std::string_view text) {
    if (text.substr(0, 3) == "\xEF\xBB\xBF") text.remove_prefix(3);
    return text;
}

// Overlong forms, surrogates and values past U+10FFFF are not UTF-8.
inline bool valid_utf8(std::string_view s) {
    for (size_t i = 0; i < s.size();) {
        const auto lead = static_cast<unsigned char>(s[i++]);
        if (lead < 0x80) continue;
        const int more = lead >= 0xC2 && lead <= 0xDF ? 1
                       : lead >= 0xE0 && lead <= 0xEF ? 2
                       : lead >= 0xF0 && lead <= 0xF4 ? 3 : 0;
        if (!more || s.size() - i < static_cast<size_t>(more)) return false;
        uint32_t code = lead & (0x3F >> more);
        for (int k = 0; k < more; k++) {
            const auto c = static_cast<unsigned char>(s[i++]);
            if ((c & 0xC0) != 0x80) return false;
            code = (code << 6) | (c & 0x3F);
        }
        if (more == 2 && (code < 0x800 || (code >= 0xD800 && code <= 0xDFFF))) return false;
        if (more == 3 && (code < 0x10000 || code > 0x10FFFF)) return false;
    }
    return true;
}

}  // namespace spirula
