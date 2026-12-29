#include "data/ImageProbe.h"
#include "data/StreamInput.h"

#include "core/ImageFile.h"
#include "external/stb_image.h"

#include <cctype>
#include <filesystem>

bool probe_image_header(const char* path, imagefile::Info& info) {
    if (!path || !*path) return false;
    if (const auto* input = spirula::stream_input::active())
        if (const auto* facts = input->image(path)) {
            info.width = facts->width;
            info.height = facts->height;
            info.channels = facts->channels;
            return true;
        }
    if (imagefile::handles(path)) return imagefile::probe(path, info).empty();
    return stbi_info(path, &info.width, &info.height, &info.channels) != 0;
}

bool probe_image_size(const char* path, int* w, int* h) {
    imagefile::Info info;
    if (!probe_image_header(path, info)) return false;
    *w = info.width;
    *h = info.height;
    return true;
}

namespace {

bool header_has_alpha(const std::string& path) {
    std::string ext = std::filesystem::path(path).extension().string();
    for (char& c : ext) c = (char)std::tolower((unsigned char)c);
    if (ext == ".jpg" || ext == ".jpeg") return false;
    imagefile::Info info;
    return probe_image_header(path.c_str(), info) && (info.channels == 2 || info.channels == 4);
}

}  // namespace

bool image_has_transparency(const std::string& path) {
    std::shared_ptr<const void> source;
    if (const auto* input = spirula::stream_input::active()) {
        // Declared streamed views answer without opening the file.
        if (const auto* facts = input->image(path)) return facts->has_transparency;
        source = input->ensure_local(path);
    }
    if (imagefile::handles(path)) {
        imagefile::Info info;
        imagefile::Options opt;
        opt.channels = 4;
        std::vector<uint8_t> px;
        if (!imagefile::decode_srgb8(path, opt, info, px).empty()) return false;
        for (size_t i = 3; i < px.size(); i += 4)
            if (px[i] < 255) return true;
        return false;
    }
    int w = 0, h = 0, ch = 0;
    stbi_uc* px = stbi_load(path.c_str(), &w, &h, &ch, 0);
    if (!px) return false;
    bool found = false;
    if (ch == 2 || ch == 4)
        for (size_t i = 0, n = (size_t)w * h; i < n && !found; i++)
            found = px[i * ch + ch - 1] < 255;
    stbi_image_free(px);
    return found;
}

std::vector<uint8_t> probe_alpha_masks(const std::vector<std::string>& paths) {
    std::vector<uint8_t> flags(paths.size(), 0);
    std::vector<size_t> with_alpha;
    for (size_t i = 0; i < paths.size(); i++)
        if (header_has_alpha(paths[i])) {
            flags[i] = 1;
            with_alpha.push_back(i);
        }
    if (with_alpha.empty()) return {};
    // First, middle and last: a capture exported one way is exported that way
    // throughout, and a full decode of each costs as much as loading it.
    const size_t n = with_alpha.size();
    for (size_t k : {(size_t)0, n / 2, n - 1})
        if (image_has_transparency(paths[with_alpha[k]])) return flags;
    return {};
}
