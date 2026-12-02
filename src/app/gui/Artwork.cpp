// Artwork.cpp -- see Artwork.h.

#include "app/gui/Artwork.h"

#include "app/gui/GlLoader.h"
#include "app_generated/app_artwork.h"
#include "core/LicenseConsent.h"
#include "external/stb_image.h"
#include "i18n/catalog/Gui.h"

#include <GLFW/glfw3.h>

#include <algorithm>
#include <fstream>
#include <string>
#include <utility>
#include <vector>

#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif
#ifndef GL_TEXTURE_MAX_LEVEL
#define GL_TEXTURE_MAX_LEVEL 0x813D
#endif

namespace msg = spirula::i18n::msg::gui;

namespace gui {

namespace {

constexpr int kCount = (int)(sizeof(kEmbeddedArtwork) / sizeof(kEmbeddedArtwork[0]));

// An id missing here is shown as itself.
const struct {
    const char* id;
    const spirula::i18n::Msg* name;
} kNames[] = {
    {"rainbow", &msg::artwork_rainbow},   {"pearls", &msg::artwork_pearls},
    {"quilling", &msg::artwork_quilling}, {"stairwell", &msg::artwork_stairwell},
    {"specimen", &msg::artwork_specimen}, {"paperweight", &msg::artwork_paperweight},
    {"abyss", &msg::artwork_abyss},       {"galaxy", &msg::artwork_galaxy},
    {"beach", &msg::artwork_beach},       {"armillary", &msg::artwork_armillary},
    {"ribbon", &msg::artwork_ribbon},     {"neon", &msg::artwork_neon},
    {"engraving", &msg::artwork_engraving}, {"jetty", &msg::artwork_jetty},
};

struct Pixels {
    int w = 0, h = 0;
    std::vector<unsigned char> rgba;
};

Pixels decode(const unsigned char* data, size_t size) {
    Pixels p;
    int comp = 0;
    unsigned char* px = stbi_load_from_memory(data, (int)size, &p.w, &p.h, &comp, 4);
    if (!px) return Pixels{};
    p.rgba.assign(px, px + (size_t)p.w * p.h * 4);
    stbi_image_free(px);
    return p;
}

// Each pixel the mean of the 2 x 2 below it; an odd last row or column is dropped.
Pixels halve(const Pixels& s) {
    Pixels d;
    d.w = std::max(1, s.w / 2);
    d.h = std::max(1, s.h / 2);
    d.rgba.resize((size_t)d.w * d.h * 4);
    const int sx = s.w > 1 ? 1 : 0, sy = s.h > 1 ? 1 : 0;
    for (int y = 0; y < d.h; y++)
        for (int x = 0; x < d.w; x++)
            for (int c = 0; c < 4; c++) {
                auto at = [&](int xx, int yy) { return (int)s.rgba[((size_t)yy * s.w + xx) * 4 + c]; };
                const int x0 = 2 * x, y0 = 2 * y;
                d.rgba[((size_t)y * d.w + x) * 4 + c] = (unsigned char)(
                    (at(x0, y0) + at(x0 + sx, y0) + at(x0, y0 + sy) + at(x0 + sx, y0 + sy) + 2) / 4);
            }
    return d;
}

// With mipmaps, down to 1 x 1: the icon is drawn from 256 px down to a menu bar's 16.
unsigned upload(Pixels p, bool mips) {
    if (p.rgba.empty()) return 0u;
    unsigned id = 0;
    glGenTextures(1, &id);
    glBindTexture(GL_TEXTURE_2D, id);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, mips ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    int level = 0;
    for (;; level++) {
        glTexImage2D(GL_TEXTURE_2D, level, GL_RGBA, p.w, p.h, 0, GL_RGBA, GL_UNSIGNED_BYTE, p.rgba.data());
        if (!mips || (p.w == 1 && p.h == 1)) break;
        p = halve(p);
    }
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, level);
    return id;
}

struct Slot {
    bool made = false;
    unsigned tex = 0;
    int w = 0, h = 0;
};

Slot& slot(std::vector<Slot>& cache, int i) {
    if (cache.empty()) cache.resize(kCount);
    return cache[std::clamp(i, 0, kCount - 1)];
}

}  // namespace

int artwork_count() { return kCount; }

Artwork artwork(int i) {
    const EmbeddedArtwork& e = kEmbeddedArtwork[std::clamp(i, 0, kCount - 1)];
    return {e.id, e.icon, e.icon_size, e.banner, e.banner_size};
}

int artwork_index(const std::string& id) {
    for (int i = 0; i < kCount; i++)
        if (id == kEmbeddedArtwork[i].id) return i;
    return 0;
}

const char* artwork_name(int i) {
    const char* id = artwork(i).id;
    for (const auto& n : kNames)
        if (std::string(n.id) == id) return n.name->get();
    return id;
}

int saved_artwork(const char* key) {
    const std::string path = spirula::license::settings_path();
    if (path.empty()) return 0;
    std::ifstream f(path);
    const std::string want = std::string(key) + "=";
    for (std::string s; std::getline(f, s);) {
        while (!s.empty() && (s.back() == '\r' || s.back() == '\n')) s.pop_back();
        if (s.compare(0, want.size(), want) == 0) return artwork_index(s.substr(want.size()));
    }
    return 0;
}

unsigned artwork_icon_texture(int i) {
    static std::vector<Slot> cache;
    Slot& s = slot(cache, i);
    if (!std::exchange(s.made, true)) {
        const Artwork a = artwork(i);
        s.tex = upload(decode(a.icon, a.icon_size), true);
    }
    return s.tex;
}

unsigned artwork_banner_texture(int i, int* w, int* h) {
    static std::vector<Slot> cache;
    Slot& s = slot(cache, i);
    if (!std::exchange(s.made, true)) {
        const Artwork a = artwork(i);
        Pixels p = decode(a.banner, a.banner_size);
        s.w = p.w;
        s.h = p.h;
        s.tex = upload(std::move(p), false);
    }
    *w = s.w;
    *h = s.h;
    return s.tex;
}

unsigned artwork_banner_thumb(int i) {
    static std::vector<Slot> cache;
    Slot& s = slot(cache, i);
    if (!std::exchange(s.made, true)) {
        const Artwork a = artwork(i);
        s.tex = upload(halve(halve(decode(a.banner, a.banner_size))), true);
    }
    return s.tex;
}

void set_window_icon(GLFWwindow* window, int i) {
    if (!window) window = glfwGetCurrentContext();
    if (!window) return;
    const int platform = glfwGetPlatform();
    if (platform != GLFW_PLATFORM_X11 && platform != GLFW_PLATFORM_WIN32) return;
    if (i == 0 && platform == GLFW_PLATFORM_WIN32) {
        glfwSetWindowIcon(window, 0, nullptr);
        return;
    }
    // Every size from the image's own down to 16: the shell picks the nearest.
    const Artwork a = artwork(i);
    std::vector<Pixels> sizes{decode(a.icon, a.icon_size)};
    if (sizes[0].rgba.empty()) return;
    while (sizes.back().w > 16) sizes.push_back(halve(sizes.back()));
    std::vector<GLFWimage> images;
    for (Pixels& p : sizes) images.push_back(GLFWimage{p.w, p.h, p.rgba.data()});
    glfwSetWindowIcon(window, (int)images.size(), images.data());
}

}  // namespace gui
