// Host image I/O -- see nn/io/Image.h.
//
// stb_image / stb_image_write are the repository's vendored copies under
// src/external (public domain, header-only), instantiated once for the whole
// tree by external/stb_image{,_write}_impl.cpp; this file takes only their
// declarations. They pull in nothing: no libpng, no libjpeg, no ffmpeg.

#include "core/ColorSpace.h"
#include "core/ImageFile.h"
#include "core/PngWrite.h"
#include "nn/core/Log.h"
#include "nn/core/Parallel.h"
#include "nn/io/Image.h"

#include "external/stb_image.h"
#include "external/stb_image_write.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <limits>
#include <memory>
#include <vector>

namespace nn {

Image load_image(const std::string& path, const std::string& gamut,
                 std::optional<bool> is_linear, const colorspace::Exposure& exposure) {
    Image img;
    int w = 0, h = 0, c = 0;
    if (imagefile::handles(path)) {
        imagefile::Info info;
        imagefile::Options opt;
        opt.exposure = exposure;
        if (configured_parallel_threads())
            opt.threads = (int)std::min(parallel_threads(),
                                      (unsigned)std::numeric_limits<int>::max());
        const std::string err =
            imagefile::decode_srgb8(path, opt, info, img.data, gamut, is_linear);
        if (!err.empty()) {
            NN_LOG_ERROR("load_image: cannot read '%s': %s\n", path.c_str(), err.c_str());
            return Image();
        }
        img.width = info.width;
        img.height = info.height;
        img.channels = 3;
        return img;
    }
    std::unique_ptr<uint8_t, decltype(&stbi_image_free)> data(
        stbi_load(path.c_str(), &w, &h, &c, 3), &stbi_image_free);
    if (!data) {
        NN_LOG_ERROR("load_image: cannot read '%s': %s\n", path.c_str(),
                       stbi_failure_reason() ? stbi_failure_reason() : "unknown format");
        return img;
    }
    img.width = w;
    img.height = h;
    img.channels = 3;
    img.data.assign(data.get(), data.get() + (size_t)w * h * 3);
    data.reset();
    colorspace::to_srgb_inplace(img.data.data(), (size_t)w * h, gamut,
                                is_linear.value_or(false));
    colorspace::expose_srgb8_inplace(
        img.data.data(), img.data.size(),
        colorspace::exposure_gain_srgb8(exposure, img.data.data(), (size_t)w, (size_t)h));
    return img;
}

namespace {

struct CheckedFile {
    std::FILE* file;
    bool ok;
};

void write_checked(void* context, void* data, int size) {
    auto* out = static_cast<CheckedFile*>(context);
    out->ok = out->ok && std::fwrite(data, 1, (size_t)size, out->file) == (size_t)size;
}

// stbi_write_png/jpg ignore the fwrite and fclose results and report success
// over a truncated file, so the file side is done here.
template <class Encode>
bool save_checked(const std::string& path, Encode encode) {
    CheckedFile out{std::fopen(path.c_str(), "wb"), true};
    if (!out.file) return false;
    const bool encoded = encode(&out) != 0;
    if (std::fclose(out.file) == 0 && out.ok && encoded) return true;
    std::remove(path.c_str());
    return false;
}

}  // namespace

bool save_image(const Image& image, const std::string& path, int quality) {
    if (image.empty() || image.width <= 0 || image.height <= 0) {
        NN_LOG_ERROR("save_image: empty image\n");
        return false;
    }
    return save_checked(path, [&](CheckedFile* out) {
        return quality >= 0 && quality <= 100
            ? stbi_write_jpg_to_func(write_checked, out, image.width, image.height,
                                     image.channels, image.data.data(), quality)
            : stbi_write_png_to_func(write_checked, out, image.width, image.height,
                                     image.channels, image.data.data(),
                                     image.width * image.channels);
    });
}

bool save_gray_png(const uint8_t* data, int width, int height,
                   const std::string& path) {
    if (!data || width <= 0 || height <= 0) {
        NN_LOG_ERROR("save_gray_png: empty image\n");
        return false;
    }
    // Sub at level 2: 6x sooner than stb's deflate and half its size on a
    // 1920x1920 mask (6 vs 38 ms, 23 vs 47 KB).
    return save_checked(path, [&](CheckedFile* out) {
        const std::vector<uint8_t> png =
            png::encode(data, width, height, 1, 8, 2, png::Filter::Sub);
        if (png.empty()) return false;
        write_checked(out, (void*)png.data(), (int)png.size());
        return true;
    });
}

}  // namespace nn
