// Image and byte writes that fail when the file did not reach disk whole, and leave none then.
// stbi_write_png/jpg ignore the fwrite and fclose results, so the file side is done here.
#pragma once

#include "external/stb_image_write.h"

#include <cstddef>
#include <cstdio>
#include <filesystem>
#include <system_error>

namespace spirula {

struct CheckedFile {
    std::FILE* file;
    bool ok;
};

inline void write_checked(void* context, void* data, int size) {
    auto* out = static_cast<CheckedFile*>(context);
    out->ok = out->ok && std::fwrite(data, 1, (size_t)size, out->file) == (size_t)size;
}

template <class Encode>
bool save_checked(const std::filesystem::path& path, Encode encode) {
#ifdef _WIN32
    CheckedFile out{_wfopen(path.c_str(), L"wb"), true};
#else
    CheckedFile out{std::fopen(path.c_str(), "wb"), true};
#endif
    if (!out.file) return false;
    const bool encoded = encode(&out) != 0;
    if (std::fclose(out.file) == 0 && out.ok && encoded) return true;
    std::error_code ec;
    std::filesystem::remove(path, ec);
    return false;
}

inline bool write_bytes_checked(const std::filesystem::path& path, const void* data, size_t size) {
    return save_checked(path, [&](CheckedFile* out) {
        return std::fwrite(data, 1, size, out->file) == size;
    });
}

// Tightly packed rows. `quality` in 0..100 writes a JPEG, anything else a PNG.
inline bool write_image_checked(const std::filesystem::path& path, const void* pixels, int width,
                                int height, int channels, int quality = -1) {
    return save_checked(path, [&](CheckedFile* out) {
        return quality >= 0 && quality <= 100
            ? stbi_write_jpg_to_func(write_checked, out, width, height, channels, pixels, quality)
            : stbi_write_png_to_func(write_checked, out, width, height, channels, pixels,
                                     width * channels);
    });
}

}  // namespace spirula
