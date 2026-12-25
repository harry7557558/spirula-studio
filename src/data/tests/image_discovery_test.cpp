#include "data/DownscaleCache.h"
#include "data/ImageDiscovery.h"
#include "external/stb_image_write.h"

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <set>
#include <string>
#include <stdexcept>
#include <vector>

namespace fs = std::filesystem;

namespace {
int failures = 0;
void check(bool ok, const char* what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
    failures += !ok;
}
bool image(const fs::path& path) { return path.extension() == ".png"; }
void write_image(const fs::path& path) {
    fs::create_directories(path.parent_path());
    const std::vector<uint8_t> pixels(16 * 12 * 3, 127);
    if (!stbi_write_png(path.string().c_str(), 16, 12, 3, pixels.data(), 16 * 3))
        throw std::runtime_error("could not write fixture");
}
std::set<std::string> discover(const fs::path& root, bool ignored = false) {
    std::set<std::string> found;
    for (fs::recursive_directory_iterator it(root), end; it != end; ++it) {
        if (ignored ? image_discovery::skip_ignored(it) : image_discovery::skip_cache(it))
            continue;
        if (it->is_regular_file() && image(it->path()))
            found.insert(it->path().lexically_relative(root).generic_string());
    }
    return found;
}

// A copy where the cache writes it, and the marker its first store leaves.
fs::path write_level(const fs::path& source, const fs::path& image_dir) {
    std::string folder;
    const fs::path level = dscache::path_for(source.string(), image_dir.string(), 2, &folder);
    const std::vector<uint8_t> pixels(4 * 3 * 3, 127);
    std::vector<uint8_t> bytes = dscache::encode(dscache::Format::Png, pixels.data(), 4, 3, 3, 8);
    if (!dscache::store(level.string(), bytes, folder)) throw std::runtime_error("could not store level");
    return level;
}
}  // namespace

int main() {
    const fs::path root = fs::temp_directory_path() /
        ("spirula-image-discovery-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    const fs::path images = root / "images";
    const fs::path source = images / "cam0" / "frame.png";
    write_image(source);
    const fs::path level = write_level(source, images);
    check(level == root / "images_2" / "cam0" / "frame.png" &&
              fs::exists(root / "images_2" / image_discovery::kDownscaleMarker),
          "a level lands in images_2/ and marks it");
    check(!image_discovery::holds_images_outside(root, images, image),
          "generated levels do not stop SfM auto from choosing dataset/images");
    check(discover(root) == std::set<std::string>{"images/cam0/frame.png"},
          "dataset-root discovery returns the photograph without its generated level");
    check(discover(root / "images_2").empty() && image_discovery::generated_cache(level),
          "direct discovery of a marked folder remains empty");

    const fs::path external = root / "photos" / "rig0" / "frame.png";
    write_image(external);
    const fs::path external_level = write_level(external, images);
    check(external_level == root / "photos" / "rig0_2" / "frame.png",
          "an image outside the image folder caches beside its own folder");
    check(discover(root / "photos") == std::set<std::string>{"rig0/frame.png"},
          "nested external-source fallback levels never become source photographs");
    check(image_discovery::holds_images_outside(root, images, image),
          "a real external photograph still prevents narrowing the dataset root");

    write_image(root / ".photos" / "hidden.png");
    write_image(root / "images_4" / "own.png");
    write_image(root / "day" / "a.png");
    write_image(root / "day_2" / "b.png");
    write_image(root / "marked" / "c.png");
    std::FILE* f = std::fopen((root / "marked" / image_discovery::kDownscaleMarker).string().c_str(), "wb");
    if (f) std::fclose(f);
    check(discover(root) == std::set<std::string>{"images/cam0/frame.png", "photos/rig0/frame.png",
              ".photos/hidden.png", "images_4/own.png", "day/a.png", "day_2/b.png", "marked/c.png"},
          "unmarked <name>_<digits> folders and a marker outside one stay discoverable");

    const fs::path kept = root / "kept";
    write_image(kept / "images" / "a.png");
    for (const char* dir : {"images_previous", "masks_previous_2", "depths_previous",
                            "normals_previous_3"})
        write_image(kept / dir / "a.png");
    write_image(kept / "images_previous_trip" / "a.png");
    check(discover(kept, true) == std::set<std::string>{"images/a.png",
              "images_previous_trip/a.png"},
          "earlier results are not photographs; other names are");

    check(image_discovery::is_hidden("._IMG_0001.HEIC") &&
              image_discovery::is_hidden(".DS_Store") &&
              image_discovery::is_hidden(".Trashes"),
          "dot-prefixed filenames and directories are hidden");
    check(!image_discovery::is_hidden("IMG_0001.HEIC") &&
              !image_discovery::is_hidden(".") &&
              !image_discovery::is_hidden("..") &&
              !image_discovery::is_hidden("/tmp/.hidden_parent/IMG_0001.HEIC"),
          "ordinary filenames, dot traversal, and hidden ancestor folders are not hidden");

    write_image(root / "images" / "._frame.png");
    write_image(root / "._outside.png");
    write_image(root / ".AppleDouble" / "frame.png");
    write_image(root / ".Trashes" / "frame.png");
    check(discover(root / "images", /*ignored=*/true) == std::set<std::string>{"cam0/frame.png"},
          "skip_ignored skips AppleDouble sidecars");
    check(discover(root / ".photos", /*ignored=*/true) == std::set<std::string>{"hidden.png"},
          "images directly inside a dot-prefixed root remain discoverable");

    const fs::path clean_root = root / "clean_root";
    const fs::path clean_images = clean_root / "images";
    write_image(clean_images / "real.png");
    write_image(clean_root / "._outside.png");
    write_image(clean_root / ".hidden.png");
    write_image(clean_root / ".AppleDouble" / "sidecar.png");
    write_image(clean_root / ".Trashes" / "trashed.png");
    check(!image_discovery::holds_images_outside(clean_root, clean_images, image),
          "hidden files and hidden folders outside images/ do not block narrowing");
    fs::remove_all(root);
    return failures != 0;
}
