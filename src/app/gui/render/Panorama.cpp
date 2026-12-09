// Panorama.cpp -- see Panorama.h.

#include "app/gui/render/Panorama.h"

#include "checkpoint/BackgroundExport.h"
#include "core/ColorSpace.h"
#include "core/ExrImage.h"
#include "core/WebpReader.h"
#include "external/stb_image.h"
#include "i18n/catalog/Render.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace msg = spirula::i18n::msg::render;
using spirula::i18n::format;

namespace gui::render {

void halve(std::vector<uint8_t>& rgb, int& w, int& h) {
    const int nw = std::max(w / 2, 1), nh = std::max(h / 2, 1);
    std::vector<uint8_t> out((size_t)nw * (size_t)nh * 3);
    for (int y = 0; y < nh; y++)
        for (int x = 0; x < nw; x++)
            for (int c = 0; c < 3; c++) {
                int sum = 0;
                for (int d = 0; d < 4; d++) {
                    const int sx = std::min(2 * x + (d & 1), w - 1);
                    const int sy = std::min(2 * y + (d >> 1), h - 1);
                    sum += rgb[((size_t)sy * (size_t)w + (size_t)sx) * 3 + (size_t)c];
                }
                out[((size_t)y * (size_t)nw + (size_t)x) * 3 + (size_t)c] = (uint8_t)((sum + 2) / 4);
            }
    rgb.swap(out);
    w = nw;
    h = nh;
}

std::string load_panorama(const std::string& path, int transfer, std::vector<uint8_t>& rgb,
                          int& w, int& h, ckpt::SkyImageFrame* frame) {
    if (frame) *frame = ckpt::SkyImageFrame::Other;
    const std::filesystem::path file = std::filesystem::u8path(path);
    std::error_code ec;
    if (!std::filesystem::is_regular_file(file, ec))
        return format(msg::background_image_missing, {path});
    auto unreadable = [&](const char* why) {
        return format(msg::background_image_unreadable, {path, std::string(why ? why : "")});
    };
    const auto t = (colorspace::Transfer)transfer;
    auto encode = [t](float linear) {
        const float v = colorspace::tone_encode(linear, t);
        if (!std::isfinite(v)) return (uint8_t)(v > 0.0f ? 255 : 0);
        return (uint8_t)(std::clamp(v, 0.0f, 1.0f) * 255.0f + 0.5f);
    };
    if (exr::is_exr(path)) {
        exr::Options opt;
        exr::Info info;
        std::vector<float> px;
        if (const std::string e = exr::decode(path, opt, info, px); !e.empty())
            return unreadable(e.c_str());
        w = info.width;
        h = info.height;
        const int64_t n = (int64_t)w * h;
        if (w <= 0 || h <= 0 || px.size() < (size_t)n * 3) return unreadable("no pixels");
        const colorspace::Srgb8Encoder to709(info.gamut, info.is_linear);
        rgb.resize((size_t)n * 3);
#pragma omp parallel for schedule(static)
        for (int64_t i = 0; i < n; i++) {
            float v[3];
            to709.to_linear(&px[(size_t)i * 3], 3, v);
            for (int c = 0; c < 3; c++) rgb[(size_t)i * 3 + (size_t)c] = encode(v[c]);
        }
        return "";
    }
    std::vector<unsigned char> bytes;
    {
        std::ifstream in(file, std::ios::binary | std::ios::ate);
        const std::streamoff n = in ? (std::streamoff)in.tellg() : -1;
        if (n <= 0) return unreadable("empty");
        if (n > INT_MAX) return unreadable("over 2 GB");
        bytes.resize((size_t)n);
        in.seekg(0);
        if (!in.read((char*)bytes.data(), n)) return unreadable("read failed");
    }
    uint8_t lut[256];
    for (int c = 0; c < 256; c++) lut[c] = encode(colorspace::srgb_to_linear((float)c / 255.0f));
    if (bytes.size() >= 12 && !std::memcmp(bytes.data(), "RIFF", 4) &&
        !std::memcmp(bytes.data() + 8, "WEBP", 4)) {
        std::vector<uint8_t> rgba;
        std::string why;
        if (!spirula::decode_webp_lossless(bytes.data(), bytes.size(), rgba, w, h, &why))
            return unreadable(why.c_str());
        if (frame) *frame = ckpt::sky_image_frame(file, bytes.data(), bytes.size());
        const size_t n = (size_t)w * (size_t)h;
        for (size_t i = 0; i < n; i++)
            for (size_t c = 0; c < 3; c++) rgba[i * 3 + c] = lut[rgba[i * 4 + c]];
        rgba.resize(n * 3);
        rgb.swap(rgba);
        return "";
    }
    const int len = (int)bytes.size();
    int comp = 0;
    if (stbi_is_hdr_from_memory(bytes.data(), len)) {
        float* fp = stbi_loadf_from_memory(bytes.data(), len, &w, &h, &comp, 3);
        if (!fp) return unreadable(stbi_failure_reason());
        rgb.resize((size_t)w * (size_t)h * 3);
        const int64_t n = (int64_t)rgb.size();
#pragma omp parallel for schedule(static)
        for (int64_t i = 0; i < n; i++) rgb[(size_t)i] = encode(fp[i]);
        stbi_image_free(fp);
        return "";
    }
    unsigned char* px = stbi_load_from_memory(bytes.data(), len, &w, &h, &comp, 3);
    if (!px) return unreadable(stbi_failure_reason());
    rgb.resize((size_t)w * (size_t)h * 3);
    for (size_t i = 0; i < rgb.size(); i++) rgb[i] = lut[px[i]];
    stbi_image_free(px);
    return "";
}

}  // namespace gui::render
