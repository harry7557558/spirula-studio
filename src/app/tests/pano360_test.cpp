// pano360 -- how a GoPro .360's two tracks are recognised (app/Pano360.h): the
// shapes and tags of every mode met so far, and the frame evidence that settles
// a MAX 2 at 8K, whose two firmware layouts share one shape and one set of tags.

#include "app/Pano360.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

namespace {

int g_failures = 0;

void expect(bool ok, const std::string& what) {
    std::printf("%s  %s\n", ok ? "ok  " : "BAD ", what.c_str());
    if (!ok) g_failures++;
}

app::Pano360Meta gopro(std::vector<uint32_t> pmod) { return {"EACO", std::move(pmod)}; }

void detect(int w, int h, const app::Pano360Meta& meta, bool eac, int face, int strip,
            int alt_face, int alt_margin, const std::string& what) {
    app::Pano360Layout l, alt;
    const bool ok = app::pano360_detect(2, w, h, meta, l, &alt);
    expect(ok && l.sphere() != eac && l.face == face && l.strip == strip &&
               alt.face == alt_face && alt.margin == alt_margin,
           what + ": face " + std::to_string(l.face) + ", strip " + std::to_string(l.strip) +
               ", alt face " + std::to_string(alt.face) + " margin " + std::to_string(alt.margin));
}

// A scene with detail at every scale a half-size track resolves.
float scene(const float d[3]) {
    static const float k[8][4] = {{0.3f, 0.9f, -0.2f, 31}, {-0.7f, 0.1f, 0.7f, 47},
                                  {0.5f, -0.5f, 0.7f, 63}, {0.9f, 0.3f, 0.3f, 23},
                                  {-0.2f, 0.8f, 0.6f, 71}, {0.6f, 0.6f, -0.5f, 89},
                                  {-0.9f, -0.2f, 0.4f, 37}, {0.1f, -0.9f, -0.4f, 53}};
    float v = 0.0f;
    for (const auto& c : k) v += std::sin(c[3] * (c[0] * d[0] + c[1] * d[1] + c[2] * d[2]) + c[3]);
    return 128.0f + 14.0f * v;
}

// Track 0 as a MAX writes it, at `k` of its size: each lens runs half a strip
// past the seam, so the half strip after the cut repeats the one before it.
std::vector<uint8_t> eac_track(const app::Pano360Layout& l, double k, int& w, int& h) {
    w = (int)std::lround(l.track_w * k);
    h = (int)std::lround(l.track_h * k);
    std::vector<uint8_t> px((size_t)w * h);
    const int half = l.face / 2;
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++) {
            float x = (float)((i + 0.5) / k - 0.5);
            const float y = (float)((j + 0.5) / k - 0.5);
            for (int seam = 0; seam < 2; seam++) {
                const float s0 = (float)(seam == 0 ? half : l.track_w - half - l.strip);
                if (x >= s0 && x < s0 + l.strip * 0.5f) x += (float)l.strip;
                else if (x >= s0 + l.strip * 0.5f && x < s0 + l.strip) x -= (float)l.strip;
            }
            float d[3] = {0, 0, 1};
            app::pano360_direction(l, 0, x, y, d);
            px[(size_t)j * w + i] = (uint8_t)std::lround(scene(d));
        }
    return px;
}

// Track 0 as a MAX 2 writes its panorama: the far side repeated as padding.
std::vector<uint8_t> sphere_track(const app::Pano360Layout& l, double k, int& w, int& h) {
    w = (int)std::lround(l.track_w * k);
    h = (int)std::lround(l.track_h * k);
    std::vector<uint8_t> px((size_t)w * h);
    const float period = (float)l.canvasW();
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++) {
            float x = (float)((i + 0.5) / k - 0.5);
            const float y = (float)((j + 0.5) / k - 0.5);
            if (x < l.margin) x += period;
            else if (x >= l.track_w - l.margin) x -= period;
            float d[3] = {0, 0, 1};
            app::pano360_direction(l, 0, x, y, d);
            px[(size_t)j * w + i] = (uint8_t)std::lround(scene(d));
        }
    return px;
}

void settle(int tw, int th, std::vector<uint32_t> pmod, const std::string& what) {
    app::Pano360Layout eac, sphere;
    app::pano360_detect(2, tw, th, gopro(std::move(pmod)), eac, &sphere);
    int w = 0, h = 0;
    app::Pano360Evidence e;
    std::vector<uint8_t> px = eac_track(eac, 0.5, w, h);
    const bool got = app::pano360_evidence(eac, sphere, px.data(), w, h, e);
    expect(got && e.strip > 0.8f &&
               app::pano360_verdict({e}) == app::Pano360Verdict::Eac,
           what + " cube map: strip " + std::to_string(e.strip) + ", wrap " +
               std::to_string(e.wrap));
    px = sphere_track(sphere, 0.5, w, h);
    app::pano360_evidence(eac, sphere, px.data(), w, h, e);
    expect(e.strip < 0.2f && e.wrap > 0.8f &&
               app::pano360_verdict({e}) == app::Pano360Verdict::Sphere,
           what + " panorama: strip " + std::to_string(e.strip) + ", wrap " +
               std::to_string(e.wrap));
    // A lens cap: nothing either way, so neither is chosen.
    std::fill(px.begin(), px.end(), (uint8_t)16);
    app::pano360_evidence(eac, sphere, px.data(), w, h, e);
    expect(app::pano360_verdict({e, e, e}) == app::Pano360Verdict::Undecided,
           what + " dark frames stay undecided");
    expect(!app::pano360_evidence(eac, sphere, px.data(), 64, 20, e),
           what + " a thumbnail is too small to say");
}

}  // namespace

int main() {
    // The original MAX: shape alone, three PMOD entries, never a panorama.
    detect(4096, 1344, gopro({32, 1408, 1376}), true, 1344, 32, 0, 0, "MAX 5.6K");
    detect(2272, 736, gopro({}), true, 736, 32, 0, 0, "MAX 3K, untagged");
    // A MAX 2: 5.6K is a cube map whose PMOD places no panorama.
    detect(4096, 1344, gopro({32, 1408, 1376, 32}), true, 1344, 32, 0, 0, "MAX 2 5.6K");
    // 8K at either bitrate fits both, the cube map first.
    detect(5952, 1920, gopro({48, 2016, 2016, 48}), true, 1920, 96, 984, 1008, "MAX 2 8K high");
    detect(5888, 1920, gopro({32, 1984, 1984, 32}), true, 1920, 64, 976, 992,
           "MAX 2 8K standard");

    app::Pano360Layout l;
    expect(!app::pano360_detect(2, 2880, 2880, {}, l), "two square fisheyes are no packing");
    expect(!app::pano360_detect(2, 3840, 3840, gopro({}), l), "nor when tagged");
    expect(!app::pano360_detect(1, 4096, 1344, gopro({}), l), "one track is no packing");
    expect(app::pano360_unsupported(2, 4000, 1000, gopro({})),
           "a tagged shape nothing places is unsupported");
    expect(!app::pano360_unsupported(2, 4000, 1000, {}), "an untagged one is ordinary");

    settle(5952, 1920, {48, 2016, 2016, 48}, "8K high");
    settle(5888, 1920, {32, 1984, 1984, 32}, "8K standard");

    std::printf(g_failures ? "\n%d FAILED\n" : "\nall passed\n", g_failures);
    return g_failures ? 1 : 0;
}
