// raw_decode -- camera RAW through core/RawImage.h and core/ImageFile.h.
//
// The extension rules and the refusal without LibRaw always run. With LibRaw, a
// tiny DNG built here (flat grey sensor, known white level) checks the scale
// and the colour. A real file: SPIRULA_TEST_RAW=<file> decodes it and prints
// size, time and per-channel means; SPIRULA_TEST_RAW_OUT=<file.ppm> also
// writes the 16-bit linear result.

#include "core/ImageFile.h"
#include "core/RawImage.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

constexpr int kSide = 32;
constexpr uint16_t kWhiteLevel = 16383;
constexpr float kUnitTolerance = 0.03f;

int failures = 0;

void check(bool ok, const char* what) {
    std::printf("%s  %s\n", ok ? "ok  " : "BAD ", what);
    if (!ok) failures++;
}

void put16(std::vector<uint8_t>& b, uint32_t v) {
    b.push_back((uint8_t)v);
    b.push_back((uint8_t)(v >> 8));
}
void put32(std::vector<uint8_t>& b, uint32_t v) {
    put16(b, v & 0xffff);
    put16(b, v >> 16);
}

// A little-endian TIFF directory entry; `value` is the inline value or the offset.
struct Entry {
    uint16_t tag, type;
    uint32_t count, value;
};
constexpr uint16_t kByte = 1, kAscii = 2, kShort = 3, kLong = 4, kRational = 5, kSRational = 10;

// A flat RGGB DNG: every photosite holds `level`, the camera is neutral, the
// colour matrix is the identity.
std::vector<uint8_t> flat_dng(uint16_t level) {
    const std::string model = "Spirula Test";
    const size_t entries = 17;
    const uint32_t ifd = 8;
    uint32_t extra = ifd + 2 + (uint32_t)entries * 12 + 4;
    const uint32_t model_at = extra;
    extra += (uint32_t)model.size() + 1;
    extra = (extra + 3) & ~3u;
    const uint32_t matrix_at = extra;
    extra += 9 * 8;
    const uint32_t neutral_at = extra;
    extra += 3 * 8;
    const uint32_t pixels_at = extra;
    const uint32_t pixel_bytes = kSide * kSide * 2;

    const std::vector<Entry> list = {
        {254, kLong, 1, 0},
        {256, kLong, 1, kSide},
        {257, kLong, 1, kSide},
        {258, kShort, 1, 16},
        {259, kShort, 1, 1},
        {262, kShort, 1, 32803},
        {273, kLong, 1, pixels_at},
        {277, kShort, 1, 1},
        {278, kLong, 1, kSide},
        {279, kLong, 1, pixel_bytes},
        {33421, kShort, 2, 2 | (2u << 16)},
        {33422, kByte, 4, 0 | (1u << 8) | (1u << 16) | (2u << 24)},
        {50706, kByte, 4, 1 | (4u << 8)},
        {50708, kAscii, (uint32_t)model.size() + 1, model_at},
        {50717, kLong, 1, kWhiteLevel},
        {50721, kSRational, 9, matrix_at},
        {50728, kRational, 3, neutral_at},
    };
    std::vector<uint8_t> b = {'I', 'I', 42, 0};
    put32(b, ifd);
    put16(b, (uint16_t)list.size());
    for (const Entry& e : list) {
        put16(b, e.tag);
        put16(b, e.type);
        put32(b, e.count);
        put32(b, e.value);
    }
    put32(b, 0);
    b.insert(b.end(), model.begin(), model.end());
    b.push_back(0);
    b.resize(matrix_at, 0);
    for (int i = 0; i < 9; i++) {
        put32(b, i % 4 == 0 ? 1000000u : 0u);
        put32(b, 1000000u);
    }
    for (int i = 0; i < 3; i++) {
        put32(b, 1000000u);
        put32(b, 1000000u);
    }
    for (int i = 0; i < kSide * kSide; i++) put16(b, level);
    return b;
}

void extensions() {
    check(rawimage::is_raw_ext(".nef") && rawimage::is_raw_ext(".NEF"), "ext: NEF in any case");
    for (const char* e : {".nrw", ".cr2", ".cr3", ".arw", ".raf", ".orf", ".rw2", ".pef"})
        check(rawimage::is_raw_ext(e), e);
    check(!rawimage::is_raw_ext(".jpg") && !rawimage::is_raw_ext(".tif") &&
              !rawimage::is_raw_ext("") && !rawimage::is_raw_ext(".nef2"),
          "ext: other formats are not RAW");
    check(rawimage::is_raw_ext(".dng") == rawimage::available(),
          "ext: DNG is RAW only when LibRaw is built");
    check(rawimage::is_raw("/some/dir.nef/DSC_0001.NEF") && !rawimage::is_raw("/some/x.nef/y.png"),
          "ext: the file's own extension counts");
}

void refusal(const std::filesystem::path& dir) {
    const std::string path = (dir / "bogus.nef").string();
    std::ofstream(path) << "not a raw file";

    check(imagefile::handles(path), "handles: a .nef is taken by the RAW reader");
    imagefile::Info info;
    const std::string probe_error = imagefile::probe(path, info);
    check(!probe_error.empty(), "probe: a file that is no RAW is refused");

    std::vector<uint8_t> px;
    imagefile::Options opt;
    const std::string error = imagefile::decode_srgb8(path, opt, info, px);
    check(!error.empty(), "decode: refused with a message");
    if (!rawimage::available())
        check(error.find("LibRaw") != std::string::npos, "decode: without LibRaw the message says so");

    imagefile::DeclaredColor color;
    check(imagefile::declared_color_space(path, color) && color.is_linear && color.gamut.empty() &&
              color.format == "RAW",
          "declared: RAW is linear Rec.709");
}

void synthetic(const std::filesystem::path& dir) {
    const float levels[] = {0.25f, 0.5f};
    for (float want : levels) {
        const std::string path = (dir / "flat.dng").string();
        const std::vector<uint8_t> bytes = flat_dng((uint16_t)std::lround(want * kWhiteLevel));
        std::ofstream(path, std::ios::binary).write((const char*)bytes.data(), (std::streamsize)bytes.size());

        rawimage::Info probed, got;
        const std::string pe = rawimage::probe(path, probed);
        check(pe.empty(), "dng: probe reads the header");
        if (!pe.empty()) std::printf("     %s\n", pe.c_str());

        std::vector<uint16_t> px;
        const std::string de = rawimage::decode(path, rawimage::Options(), got, px);
        check(de.empty(), "dng: decode reads the sensor");
        if (!de.empty()) {
            std::printf("     %s\n", de.c_str());
            return;
        }
        check(got.width == probed.width && got.height == probed.height &&
                  px.size() == (size_t)got.width * got.height * 3,
              "dng: probe and decode agree on the size");

        // The patch is neutral and as bright as the file's own brightest value:
        // a per-file normalisation would lift it to white.
        const size_t mid = ((size_t)got.height / 2 * got.width + got.width / 2) * 3;
        const float r = px[mid] / 65535.0f, g = px[mid + 1] / 65535.0f, b = px[mid + 2] / 65535.0f;
        std::printf("     want %.3f, got %.4f %.4f %.4f\n", want, r, g, b);
        check(std::fabs(g - want) < kUnitTolerance * want, "dng: the white level is 1.0");
        check(std::fabs(r - g) < kUnitTolerance * want && std::fabs(b - g) < kUnitTolerance * want,
              "dng: a neutral patch stays neutral");

        std::vector<uint8_t> srgb;
        imagefile::Info info;
        const std::string se = imagefile::decode_srgb8(path, imagefile::Options(), info, srgb);
        check(se.empty() && srgb.size() == px.size(), "dng: decode_srgb8 through imagefile");
        check(std::fabs(info.peak - want) < 0.05f, "dng: decode_srgb8 reports the peak");
    }
}

void real_file(const char* path) {
    rawimage::Info info;
    std::vector<uint16_t> px;
    const auto start = std::chrono::steady_clock::now();
    const std::string error = rawimage::decode(path, rawimage::Options(), info, px);
    const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    check(error.empty(), "real file: decodes");
    if (!error.empty()) {
        std::printf("     %s\n", error.c_str());
        return;
    }
    double sum[3] = {0, 0, 0};
    for (size_t i = 0; i < px.size(); i++) sum[i % 3] += px[i];
    const double n = (double)px.size() / 3.0;
    std::printf("     %d x %d, %.2f s, mean %.4f %.4f %.4f\n", info.width, info.height, secs,
                sum[0] / n / 65535.0, sum[1] / n / 65535.0, sum[2] / n / 65535.0);

    rawimage::Info probed;
    check(rawimage::probe(path, probed).empty() && probed.width == info.width &&
              probed.height == info.height,
          "real file: probe agrees with decode");

    const char* out = std::getenv("SPIRULA_TEST_RAW_OUT");
    if (!out) return;
    std::ofstream f(out, std::ios::binary);
    f << "P6\n" << info.width << " " << info.height << "\n65535\n";
    for (uint16_t v : px) {
        f.put((char)(v >> 8));
        f.put((char)(v & 0xff));
    }
}

}  // namespace

int main() {
    const std::filesystem::path dir =
        std::filesystem::temp_directory_path() / "spirula_raw_decode_test";
    std::filesystem::create_directories(dir);

    extensions();
    refusal(dir);
    if (rawimage::available()) {
        synthetic(dir);
        if (const char* real = std::getenv("SPIRULA_TEST_RAW")) real_file(real);
    } else {
        std::printf("skip  no LibRaw in this build: decode tests\n");
    }

    std::filesystem::remove_all(dir);
    std::printf("\n%d failures\n", failures);
    return failures ? 1 : 0;
}
