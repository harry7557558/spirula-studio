// A 360 file whose padding tag or box sizes do not fit it: placement refuses
// the padding, and the box walk ends. argv[2] runs one case.

#include "app/Pano360.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace {

int g_failures = 0;

void expect(bool ok, const char* what) {
    std::printf("%s  %s\n", ok ? "ok  " : "BAD ", what);
    std::fflush(stdout);
    if (!ok) g_failures++;
}

void padding_tag() {
    const app::Pano360Meta meta{"", {0, 0xFFFFFF80u}};
    app::Pano360Layout l;
    // One row high, so no panorama fits the track without the tag.
    expect(!app::pano360_place(app::Pano360Packing::Sphere, 4096, 1, meta, l),
           "a padding wider than the track places nothing");
    expect(app::pano360_place(app::Pano360Packing::Sphere, 4096, 1344, meta, l) && l.margin >= 0 &&
               4 * l.face <= 4096,
           "and a real track falls back to a panorama inside it");
}

void box_size() {
    // A 16-byte box, then one whose 64-bit size wraps back to the start.
    const unsigned char file[32] = {0, 0, 0, 16, 'f', 't', 'y', 'p', 0,   0,   0,   0,   0,   0,   0,   0,
                                    0, 0, 0, 1,  'f', 'r', 'e', 'e', 255, 255, 255, 255, 255, 255, 255, 240};
    const auto path = std::filesystem::temp_directory_path() / "security_media_pano360.mp4";
    std::ofstream(path, std::ios::binary).write((const char*)file, sizeof file);
    expect(!app::kandao_recording(path.string()), "a box size past the end of the file ends the walk");
    std::filesystem::remove(path);
}

}  // namespace

int main(int argc, char** argv) {
    const char* one = argc > 2 ? argv[2] : nullptr;
    if (!one || !std::strcmp(one, "padding_tag")) padding_tag();
    if (!one || !std::strcmp(one, "box_size")) box_size();
    return g_failures ? 1 : 0;
}
