// decode_webp_lossless against our encoder and, when the build found it,
// libwebp at every lossless effort: palettes, colour cache, entropy images.
// `webp_reader_test bench` also times a 2048x2048 noisy texture.
#include "core/WebpReader.h"
#include "core/WebpWriter.h"

#include <chrono>
#include <cstdio>
#include <cstring>
#include <random>
#include <string>
#include <vector>

#ifdef SS_TEST_WEBP_ENCODER
#include <webp/encode.h>
#endif

namespace {
int failures = 0;

void check(bool ok, const std::string& message) {
    if (!ok) { std::fprintf(stderr, "FAIL: %s\n", message.c_str()); ++failures; }
}

std::vector<uint8_t> pattern_rgba(int w, int h, int pattern, uint32_t seed) {
    std::vector<uint8_t> p(size_t(w) * h * 4);
    std::mt19937 rng(seed);
    std::vector<uint32_t> palette(256);
    for (uint32_t& c : palette) c = rng();
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x) {
            uint8_t* px = &p[(size_t(y) * w + x) * 4];
            for (int c = 0; c < 4; ++c) {
                uint8_t v = 0;
                switch (pattern) {
                case 0: v = uint8_t(rng()); break;
                case 1: v = uint8_t(x * 3 + y * 5 + c * 40); break;
                case 2: v = uint8_t(palette[(x / 3 + y) % 2] >> (8 * c)); break;
                case 3: v = uint8_t(palette[(x * 7 + y * 3) % 4] >> (8 * c)); break;
                case 4: v = uint8_t(palette[(x ^ y) % 13] >> (8 * c)); break;
                case 5: v = uint8_t(palette[(x / 5 + y / 3) % 200] >> (8 * c)); break;
                // Zero alpha over noise: RGB must survive under it.
                case 6: v = c == 3 ? uint8_t((x / 8) % 2 ? 255 : 0) : uint8_t(rng()); break;
                case 7: v = uint8_t((rng() % 9) + (x + y) / 4 + c); break;
                }
                px[c] = v;
            }
        }
    return p;
}

void expect_same(const std::vector<uint8_t>& encoded, const std::vector<uint8_t>& want, int w,
                 int h, const std::string& what) {
    std::vector<uint8_t> got;
    int gw = 0, gh = 0;
    std::string error;
    const bool ok = spirula::decode_webp_lossless(encoded.data(), encoded.size(), got, gw, gh, &error);
    check(ok, what + ": decodes (" + error + ")");
    if (!ok) return;
    check(gw == w && gh == h, what + ": size");
    check(got == want, what + ": pixels");
}

#ifdef SS_TEST_WEBP_ENCODER
std::vector<uint8_t> libwebp_lossless(const std::vector<uint8_t>& rgba, int w, int h, int level) {
    WebPConfig config;
    WebPPicture picture;
    if (!WebPConfigInit(&config) || !WebPConfigLosslessPreset(&config, level) || !WebPPictureInit(&picture))
        return {};
    config.exact = 1;
    picture.use_argb = 1;
    picture.width = w;
    picture.height = h;
    WebPMemoryWriter writer;
    WebPMemoryWriterInit(&writer);
    picture.writer = WebPMemoryWrite;
    picture.custom_ptr = &writer;
    std::vector<uint8_t> out;
    if (WebPPictureImportRGBA(&picture, rgba.data(), w * 4) && WebPEncode(&config, &picture))
        out.assign(writer.mem, writer.mem + writer.size);
    WebPPictureFree(&picture);
    WebPMemoryWriterClear(&writer);
    return out;
}
#endif

}  // namespace

int main(int argc, char** argv) {
    const int sizes[][2] = {{1, 1}, {1, 9}, {37, 1}, {64, 64}, {257, 131}, {1000, 7}};
    for (const auto& s : sizes)
        for (int pattern = 0; pattern < 8; ++pattern) {
            const auto rgba = pattern_rgba(s[0], s[1], pattern, 7u + uint32_t(pattern));
            const std::string what = "pattern " + std::to_string(pattern) + " " +
                                     std::to_string(s[0]) + "x" + std::to_string(s[1]);
            std::vector<uint8_t> ours;
            check(spirula::encode_webp_lossless(rgba.data(), rgba.size(), s[0], s[1], 4, ours),
                  what + ": our encoder");
            expect_same(ours, rgba, s[0], s[1], what + " (ours)");
#ifdef SS_TEST_WEBP_ENCODER
            for (int level : {0, 3, 6, 9}) {
                const auto theirs = libwebp_lossless(rgba, s[0], s[1], level);
                check(!theirs.empty(), what + ": libwebp encodes");
                expect_same(theirs, rgba, s[0], s[1], what + " (libwebp level " + std::to_string(level) + ")");
            }
#endif
        }

    // A private chunk (VP8X layout) neither hides the image nor gets lost.
    {
        const auto rgb = pattern_rgba(33, 17, 5, 9);
        const spirula::WebpChunk chunk{{'S', 'P', 'R', 'L'}, "odd"};
        std::vector<uint8_t> tagged;
        check(spirula::encode_webp_lossless(rgb.data(), rgb.size(), 33, 17, 4, tagged, &chunk),
              "tagged: our encoder");
        expect_same(tagged, rgb, 33, 17, "tagged");
        std::string payload;
        check(spirula::find_webp_chunk(tagged.data(), tagged.size(), chunk.tag, payload) &&
                  payload == chunk.payload,
              "tagged: chunk found");
        check(!spirula::find_webp_chunk(tagged.data(), tagged.size(), "ALPH", payload),
              "tagged: no other chunk");
        check(!spirula::find_webp_chunk(tagged.data(), tagged.size() - 6, chunk.tag, payload),
              "tagged: cut chunk not found");
    }

    // Damaged and foreign input fails cleanly.
    const auto rgba = pattern_rgba(64, 64, 7, 3);
    std::vector<uint8_t> encoded, out;
    spirula::encode_webp_lossless(rgba.data(), rgba.size(), 64, 64, 4, encoded);
    int w = 0, h = 0;
    std::string error;
    for (size_t cut : {size_t(10), size_t(30), encoded.size() / 2, encoded.size() - 3}) {
        std::vector<uint8_t> part(encoded.begin(), encoded.begin() + long(cut));
        check(!spirula::decode_webp_lossless(part.data(), part.size(), out, w, h, &error),
              "truncated at " + std::to_string(cut) + " fails");
    }
#ifdef SS_TEST_WEBP_ENCODER
    uint8_t* lossy = nullptr;
    const size_t lossy_size = WebPEncodeRGBA(rgba.data(), 64, 64, 256, 90.0f, &lossy);
    check(lossy_size && !spirula::decode_webp_lossless(lossy, lossy_size, out, w, h, &error),
          "lossy WebP is refused");
    WebPFree(lossy);
#endif

    if (argc > 1 && std::strcmp(argv[1], "bench") == 0) {
        const int n = 2048;
        const auto big = pattern_rgba(n, n, 7, 11);
        std::vector<uint8_t> big_encoded;
        spirula::encode_webp_lossless(big.data(), big.size(), n, n, 4, big_encoded);
        const auto start = std::chrono::steady_clock::now();
        spirula::decode_webp_lossless(big_encoded.data(), big_encoded.size(), out, w, h);
        const double s = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
        std::printf("2048x2048 ours: %.1f MB, decode %.3f s\n", big_encoded.size() / 1e6, s);
#ifdef SS_TEST_WEBP_ENCODER
        const auto theirs = libwebp_lossless(big, n, n, 6);
        const auto t0 = std::chrono::steady_clock::now();
        spirula::decode_webp_lossless(theirs.data(), theirs.size(), out, w, h);
        const double s2 = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        std::printf("2048x2048 libwebp level 6: %.1f MB, decode %.3f s\n", theirs.size() / 1e6, s2);
#endif
    }

    if (failures) {
        std::fprintf(stderr, "%d failure(s)\n", failures);
        return 1;
    }
    std::printf("webp_reader_test: ok\n");
    return 0;
}
