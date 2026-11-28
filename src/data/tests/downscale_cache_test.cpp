// downscale_cache_test -- the <image_dir>_<d>/ cache an integer
// train_resolution_divisor writes: where it goes, that a cached load trains on
// the pixels a direct one would, and that a file already there is reused when
// it fits and left alone when it does not. Host only, in a temp directory.

#include "core/PngWrite.h"
#include "data/DataManager.h"
#include "data/DatasetParser.h"
#include "data/DownscaleCache.h"

#include "external/stb_image.h"
#include "external/stb_image_write.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <vector>

#ifndef _WIN32
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace {

int g_failures = 0;

void check(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) g_failures++;
}

constexpr int W = 17, H = 13, D = 2;   // odd, so floor and ceil differ

template <typename T>
std::vector<T> pattern(int c, int top) {
    std::vector<T> px((size_t)W * H * c);
    for (int y = 0; y < H; y++)
        for (int x = 0; x < W; x++)
            for (int k = 0; k < c; k++)
                px[((size_t)y * W + x) * c + k] =
                    (T)(k == 3 ? (x * 37 + y * 11) % (top + 1)
                               : (x * 97 + y * 53 + k * 71) * 131 % (top + 1));
    return px;
}

void write_bytes(const fs::path& p, const std::vector<uint8_t>& b) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary).write((const char*)b.data(), (std::streamsize)b.size());
}

std::vector<uint8_t> read_bytes(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>()};
}

CacheMode g_mode = CacheMode::CPU;

std::vector<uint8_t> fetch(const std::string& image, const fs::path& image_dir, bool cache,
                           const float* over = nullptr, int turns = 0, int cap = 0,
                           const std::string& rounding = "floor", int progressive_divisor = 1,
                           const std::string& mask = {}) {
    DataManagerConfig cfg;
    cfg.cache_mode = g_mode;
    if (progressive_divisor > 1) {
        cfg.resolution_stages = {{0, progressive_divisor}};
        cfg.cache_progressive_images = cache;
    }
    cfg.load_masks = !mask.empty();
    cfg.load_depths = cfg.load_normals = false;
    if (cache) {
        cfg.downscale_cache_divisor = progressive_divisor > 1 ? 0 : D;
        cfg.image_dir = image_dir.string();
        cfg.downscale_rounding_mode = rounding;
    }
    if (over) {
        cfg.composite_alpha = {1};
        for (int c = 0; c < 3; c++) cfg.composite_color[c] = over[c];
    }
    if (turns) cfg.exif_quarter_turns = {(uint8_t)turns};
    std::vector<float> viewmat(16, 0.0f);
    viewmat[0] = viewmat[5] = viewmat[10] = viewmat[15] = 1.0f;
    DatasetParserConfig parser;
    parser.train_resolution_divisor = D;
    parser.max_resolution = cap;
    parser.downscale_rounding_mode = rounding;
    double w = turns & 1 ? H : W, h = turns & 1 ? W : H;
    double fx = 10, fy = 10, cx = 4, cy = 3;
    dsparse::fit_camera_resolution(parser, image, {}, w, h, fx, fy, cx, cy, nullptr);
    DataManager dm(cfg, {0}, {0}, {image}, {mask}, {}, {}, {(int)w}, {(int)h}, {}, {}, viewmat,
                   {10.0f, 10.0f, 4.0f, 3.0f}, std::vector<float>(8, 0.0f), {}, {}, {}, {},
                   {}, {}, {}, {0}, {});
    if (progressive_divisor > 1) return dm.next_train_step().subs[0]->rgb_buffer;
    DecodedBatch b;
    dm.fetch_one(0, b);
    return b.rgb_buffer;
}

// Largest per-byte difference; 16-bit buffers are compared by their samples.
int max_diff(const std::vector<uint8_t>& a, const std::vector<uint8_t>& b, bool sixteen) {
    if (a.size() != b.size()) return 1 << 20;
    int worst = 0;
    for (size_t i = 0; i < a.size(); i += sixteen ? 2 : 1) {
        const int va = sixteen ? a[i] | a[i + 1] << 8 : a[i];
        const int vb = sixteen ? b[i] | b[i + 1] << 8 : b[i];
        worst = std::max(worst, std::abs(va - vb));
    }
    return worst;
}

void test_paths(const fs::path& root) {
    const fs::path images = root / "paths" / "images";
    write_bytes(images / "a.png", png::encode(pattern<uint8_t>(3, 255).data(), W, H, 3, 8));
    write_bytes(images / "cam0" / "b.png", read_bytes(images / "a.png"));
    write_bytes(images / "c.bmp", {'B', 'M', 0, 0});
    check(fs::path(dscache::path_for((images / "a.png").string(), images.string(), 2)) ==
              root / "paths" / "images_2" / "a.png",
          "flat image -> images_2/a.png");
    check(fs::path(dscache::path_for((images / "cam0" / "b.png").string(), images.string() + "/", 4)) ==
              root / "paths" / "images_4" / "cam0" / "b.png",
          "nested image keeps its subfolder under images_4/");
    check(fs::path(dscache::path_for((images / "cam0" / "b.png").string(), "", 3)) ==
              images / "cam0_3" / "b.png",
          "outside the image dir: <parent>_3/");
    check(dscache::path_for((images / "c.bmp").string(), images.string(), 2).empty(),
          "BMP is not cached");
    check(dscache::path_for((images / "a.png").string(), images.string(), 1).empty(),
          "divisor 1 is not cached");
    const auto nested = dscache::path_for_size((images / "cam0" / "b.png").string(), 4, 3, images.string());
    const fs::path expected = images.parent_path() / ".spirula-progressive" / "images" / "4x3" / "cam0";
    check(fs::path(nested).parent_path() == expected, "nested progressive levels stay outside source images");
    check(dsparse::relative_under(nested, images.string()).empty(), "image discovery cannot ingest cache files");
}

// Cache off and on agree, and the second load comes from the written file.
void test_format(const fs::path& root, const std::string& name, const std::vector<uint8_t>& file,
                 bool sixteen, int tolerance, const float* over = nullptr, int turns = 0) {
    const fs::path images = root / name / "images";
    const fs::path src = images / ("x" + std::string(file[0] == 0xFF ? ".jpg" : ".png"));
    const fs::path cached = root / name / "images_2" / src.filename();
    write_bytes(src, file);
    const std::vector<uint8_t> direct = fetch(src.string(), images, false, over, turns);
    const std::vector<uint8_t> first = fetch(src.string(), images, true, over, turns);
    check(fs::exists(cached), name + ": cache written");
    int cw = 0, ch = 0, cn = 0;
    stbi_info(cached.string().c_str(), &cw, &ch, &cn);
    check(cw == W / D && ch == H / D, name + ": cache is floor-sized");
    check(sixteen == (stbi_is_16_bit(cached.string().c_str()) != 0), name + ": bit depth kept");
    check(max_diff(direct, first, sixteen) <= tolerance,
          name + ": cached load within " + std::to_string(tolerance) + " of a direct one (" +
              std::to_string(max_diff(direct, first, sixteen)) + ")");
    const std::vector<uint8_t> again = fetch(src.string(), images, true, over, turns);
    check(again == first, name + ": second load reads the cache");
}

void test_existing(const fs::path& root) {
    const fs::path images = root / "existing" / "images";
    const fs::path src = images / "x.png";
    const fs::path cached = root / "existing" / "images_2" / "x.png";
    write_bytes(src, png::encode(pattern<uint8_t>(3, 255).data(), W, H, 3, 8));
    const std::vector<uint8_t> direct = fetch(src.string(), images, false);

    // A ceil-sized file of one flat colour is accepted and is what loads.
    const int cw = (W + 1) / 2, chh = (H + 1) / 2;
    std::vector<uint8_t> flat((size_t)cw * chh * 3, 200);
    write_bytes(cached, png::encode(flat.data(), cw, chh, 3, 8));
    const std::vector<uint8_t> got = fetch(src.string(), images, true);
    bool all200 = !got.empty();
    for (uint8_t v : got) all200 = all200 && v == 200;
    check(all200, "existing ceil-sized file is used");

    // Wrong size: the original loads and the file is untouched.
    const std::vector<uint8_t> wrong = png::encode(flat.data(), cw + 3, chh, 3, 8);
    fs::remove(cached);
    write_bytes(cached, wrong);
    check(fetch(src.string(), images, true) == direct, "wrong-sized file: original used");
    check(read_bytes(cached) == wrong, "wrong-sized file left alone");

    // Truncated: likewise.
    std::vector<uint8_t> cut = png::encode(flat.data(), cw, chh, 3, 8);
    cut.resize(cut.size() / 2);
    fs::remove(cached);
    write_bytes(cached, cut);
    check(fetch(src.string(), images, true) == direct, "truncated file: original used");
    check(read_bytes(cached) == cut, "truncated file left alone");
}

#ifndef _WIN32
// A load that finds no cache, and then the one another load stored meanwhile,
// reads that file. A FIFO at the cache path holds the first look: its writer
// opens once the load is reading, and the load reads on when it closes. POSIX only.
void test_stored_meanwhile(const fs::path& root) {
    const fs::path images = root / "meanwhile" / "images";
    const fs::path src = images / "x.png";
    const fs::path cached = root / "meanwhile" / "images_2" / "x.png";
    const fs::path stored = root / "meanwhile" / "stored.png";
    write_bytes(src, png::encode(pattern<uint8_t>(3, 255).data(), W, H, 3, 8));
    const std::vector<uint8_t> flat((size_t)(W / D) * (H / D) * 3, 200);
    write_bytes(stored, png::encode(flat.data(), W / D, H / D, 3, 8));
    fs::create_directories(cached.parent_path());
    if (::mkfifo(cached.c_str(), 0600) != 0) {
        std::printf("skip stored meanwhile: no FIFO in the temp directory\n");
        return;
    }
    bool held = false;
    std::thread other([&] {
        const int fd = ::open(cached.c_str(), O_WRONLY);
        std::error_code ec;
        fs::rename(stored, cached, ec);
        held = fd >= 0 && !ec;
        if (fd >= 0) ::close(fd);
    });
    const std::vector<uint8_t> got = fetch(src.string(), images, true);
    // Lets `other` through had the load never looked, so that fails, not hangs.
    const int fd = ::open(cached.c_str(), O_RDONLY | O_NONBLOCK);
    other.join();
    if (fd >= 0) ::close(fd);
    bool all200 = !got.empty();
    for (uint8_t v : got) all200 = all200 && v == 200;
    check(held && all200, "a cache stored by another load mid-check is used");
}
#endif

std::vector<uint8_t> jpeg_of(const std::vector<uint8_t>& px) {
    return dscache::encode(dscache::Format::Jpeg, px.data(), W, H, 3, 8);
}

void test_capped(const fs::path& root, const std::string& name,
                 const std::vector<uint8_t>& file, bool sixteen) {
    for (const char* rounding : {"floor", "ceil", "round"}) {
        for (int turns : {0, 1}) {
            const fs::path dir = root / name / rounding / std::to_string(turns);
            const fs::path images = dir / "images";
            const fs::path src = images / (file[0] == 0xFF ? "x.jpg" : "x.png");
            const fs::path cached = dir / "images_2" / src.filename();
            const std::string label = name + " " + rounding + " turn " + std::to_string(turns);
            write_bytes(src, file);
            fetch(src.string(), images, true, nullptr, turns, 0, rounding);
            const auto uncapped = read_bytes(cached);
            fs::remove(cached);
            const auto first = fetch(src.string(), images, true, nullptr, turns, 4, rounding);
            const int short_side = std::string(rounding) == "ceil" ? 4 : 3;
            check(first.size() == (size_t)4 * short_side * 3 * (sixteen ? 2 : 1),
                  label + ": capped dimensions");
            check(read_bytes(cached) == uncapped, label + ": cap writes identical cache bytes");
            check(fetch(src.string(), images, true, nullptr, turns, 4, rounding) == first,
                  label + ": fresh and reused cache give identical capped pixels");
            const int cw = dscache::scaled_side(W, D, rounding);
            const int ch = dscache::scaled_side(H, D, rounding);
            const auto fmt = dscache::format_of(src.string());
            std::vector<uint8_t> flat8((size_t)cw * ch * 3, 200);
            std::vector<uint16_t> flat16((size_t)cw * ch * 3, 200 * 257);
            const auto replacement = dscache::encode(fmt,
                sixteen ? (const void*)flat16.data() : (const void*)flat8.data(),
                cw, ch, 3, sixteen ? 16 : 8);
            write_bytes(cached, replacement);
            const auto reused = fetch(src.string(), images, true, nullptr, turns, 4, rounding);
            bool flat = !reused.empty();
            for (uint8_t v : reused) flat &= v == 200;
            check(flat, label + ": capped load reads existing cache pixels");
            check(read_bytes(cached) == replacement, label + ": reused cache stays untouched");
        }
    }
}

void test_progressive(const fs::path& root) {
    for (bool sixteen : {false, true}) {
        for (int turns : {0, 1}) {
            const fs::path images = root / "progressive" / std::to_string(sixteen) / std::to_string(turns);
            const fs::path src = images / "rgba.png";
            const auto file = sixteen ? png::encode(pattern<uint16_t>(4, 65535).data(), W, H, 4, 16)
                                      : png::encode(pattern<uint8_t>(4, 255).data(), W, H, 4, 8);
            write_bytes(src, file);
            const float over[3] = {0.3f, 0.7f, 1.0f};
            const auto direct = fetch(src.string(), images, false, over, turns, 0, "floor", 2);
            const auto cold = fetch(src.string(), images, true, over, turns, 0, "floor", 2);
            const auto warm = fetch(src.string(), images, true, over, turns, 0, "floor", 2);
            const std::string cached = dscache::path_for_size(src.string(), W / D / 2, H / D / 2);
            check(dscache::usable_size(cached, W / D / 2, H / D / 2), "progressive native shape survives EXIF turn");
            check((stbi_is_16_bit(cached.c_str()) != 0) == sixteen, "progressive cache preserves bit depth");
            check(max_diff(direct, cold, sixteen) <= 1 && cold == warm,
                  "progressive alpha compositing agrees within one level, cold and warm are identical");
            write_bytes(cached, {'b', 'a', 'd'});
            const auto repaired = fetch(src.string(), images, true, over, turns, 0, "floor", 2);
            check(repaired == warm && dscache::usable_size(cached, W / D / 2, H / D / 2),
                  "corrupt progressive cache is repaired without changing pixels");
            const auto stamp = fs::last_write_time(src);
            fs::last_write_time(src, stamp + std::chrono::seconds(1));
            check(dscache::path_for_size(src.string(), W / D / 2, H / D / 2) != cached,
                  "source revision invalidates progressive cache key");
        }
    }
}

}  // namespace

int main() {
    const fs::path base = fs::temp_directory_path() / ("ss_downscale_cache_" + std::to_string(::rand()));
    for (CacheMode mode : {CacheMode::CPU, CacheMode::DISK}) {
        g_mode = mode;
        const fs::path root = base / (mode == CacheMode::CPU ? "cpu" : "disk");
        std::printf("-- %s\n", mode == CacheMode::CPU ? "cpu" : "disk");
        test_paths(root);
        if (mode == CacheMode::DISK) test_progressive(root);
        test_format(root, "png8", png::encode(pattern<uint8_t>(3, 255).data(), W, H, 3, 8),
                    false, 0);
        test_format(root, "png16", png::encode(pattern<uint16_t>(3, 65535).data(), W, H, 3, 16),
                    true, 0);
        const float grey[3] = {0.5f, 0.25f, 1.0f};
        test_format(root, "rgba8", png::encode(pattern<uint8_t>(4, 255).data(), W, H, 4, 8),
                    false, 1, grey);
        test_format(root, "rgba16",
                    png::encode(pattern<uint16_t>(4, 65535).data(), W, H, 4, 16), true, 1, grey);
        test_format(root, "gray8", png::encode(pattern<uint8_t>(1, 255).data(), W, H, 1, 8),
                    false, 0);
        test_format(root, "jpeg", jpeg_of(pattern<uint8_t>(3, 255)), false, 12);
        // The cache holds the file's own pixels; the turn comes from the original's EXIF.
        test_format(root, "png8_turned", png::encode(pattern<uint8_t>(3, 255).data(), W, H, 3, 8),
                    false, 0, nullptr, 1);
        const fs::path images = root / "masked" / "images";
        const auto src = images / "a.png", mask = root / "mask.png";
        write_bytes(src, png::encode(pattern<uint8_t>(3, 255).data(), W, H, 3, 8));
        std::vector<uint8_t> stripe(W * H);
        for (int i = 0; i < W * H; ++i) stripe[i] = ((i % W) & 1) ? 0 : 255;
        write_bytes(mask, png::encode(stripe.data(), W, H, 1, 8));
        const auto direct = fetch(src.string(), images, false);
        check(fetch(src.string(), images, true, nullptr, 0, 0, "floor", 1, mask.string()) == direct,
              "sidecar mask leaves the RGB cache equal to a direct resize");
        check(fs::exists(images.parent_path() / "images_2" / src.filename()),
              "masked run writes the shared downscale cache");
        check(fetch(src.string(), images, true) == direct, "mask-independent RGB survives cache reuse");
        test_existing(root);
#ifndef _WIN32
        // CPU mode loads an image once, so the load held is the one checked.
        if (mode == CacheMode::CPU) test_stored_meanwhile(root);
#endif
        test_capped(root, "cap_png8", png::encode(pattern<uint8_t>(3, 255).data(), W, H, 3, 8), false);
        test_capped(root, "cap_png16", png::encode(pattern<uint16_t>(3, 65535).data(), W, H, 3, 16), true);
        test_capped(root, "cap_jpeg", jpeg_of(pattern<uint8_t>(3, 255)), false);
    }
    std::error_code ec;
    fs::remove_all(base, ec);
    std::printf("%s\n", g_failures ? "FAILED" : "PASSED");
    return g_failures ? 1 : 0;
}
