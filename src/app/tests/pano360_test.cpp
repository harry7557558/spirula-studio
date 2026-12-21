// pano360 -- how a GoPro .360's two tracks are recognised (app/Pano360.h): the
// shapes and tags of every mode met so far, the frame evidence that tells a
// MAX 2 that repeats one lens in the other's half, and the lens mask's effect;
// and how a calibrated dual fisheye is stitched.

#include "app/Pano360.h"
#include "app/SphereLenses.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace {

int g_failures = 0;

void expect(bool ok, const std::string& what) {
    std::printf("%s  %s\n", ok ? "ok  " : "BAD ", what.c_str());
    if (!ok) g_failures++;
}

const app::Pano360Meta kGoPro{"EACO", {}};

void detect(int w, int h, const app::Pano360Meta& meta, int face, int strip,
            const std::string& what) {
    app::Pano360Layout l;
    const bool ok = app::pano360_detect(2, w, h, meta, l);
    expect(ok && l.face == face && l.strip == strip && l.lenses == 3,
           what + ": face " + std::to_string(l.face) + ", strip " + std::to_string(l.strip));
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

// Track 0 as those MAX 2 files write it: the second lens's half faces hold the
// first lens's picture turned 180 degrees about the vertical, and its strips
// no seam copy (noise here).
std::vector<uint8_t> repeat_track(const app::Pano360Layout& l, double k, int& w, int& h) {
    w = (int)std::lround(l.track_w * k);
    h = (int)std::lround(l.track_h * k);
    std::vector<uint8_t> px((size_t)w * h);
    for (int j = 0; j < h; j++)
        for (int i = 0; i < w; i++) {
            const float x = (float)((i + 0.5) / k - 0.5);
            const float y = (float)((j + 0.5) / k - 0.5);
            float d[3] = {0, 0, 1};
            if (!app::pano360_direction(l, 0, x, y, d)) {
                px[(size_t)j * w + i] = (uint8_t)(((unsigned)(i * 7919 + j * 104729) * 2654435761u) >> 24);
                continue;
            }
            if (d[2] < 0) d[0] = -d[0], d[2] = -d[2];
            px[(size_t)j * w + i] = (uint8_t)std::lround(scene(d));
        }
    return px;
}

void settle(int tw, int th, const std::string& what) {
    app::Pano360Layout eac;
    app::pano360_detect(2, tw, th, kGoPro, eac);
    int w = 0, h = 0;
    app::Pano360Evidence e;
    std::vector<uint8_t> px = eac_track(eac, 0.5, w, h);
    const bool got = app::pano360_evidence(eac, px.data(), w, h, e);
    expect(got && e.strip > 0.8f &&
               app::pano360_verdict({e}) == app::Pano360Verdict::BothLenses,
           what + " cube map: strip " + std::to_string(e.strip) + ", repeat " +
               std::to_string(e.repeat));
    px = repeat_track(eac, 0.5, w, h);
    app::pano360_evidence(eac, px.data(), w, h, e);
    expect(e.strip < 0.2f && e.repeat > 0.8f &&
               app::pano360_verdict({e}) == app::Pano360Verdict::OneLens,
           what + " one lens repeated: strip " + std::to_string(e.strip) + ", repeat " +
               std::to_string(e.repeat));
    // A lens cap: nothing either way, so neither is chosen.
    std::fill(px.begin(), px.end(), (uint8_t)16);
    app::pano360_evidence(eac, px.data(), w, h, e);
    expect(app::pano360_verdict({e, e, e}) == app::Pano360Verdict::Undecided,
           what + " dark frames stay undecided");
    expect(!app::pano360_evidence(eac, px.data(), 64, 20, e),
           what + " a thumbnail is too small to say");
}

// Each packing placed on tracks whatever their tags say, which is what the
// frames are read against and what --360-layout or the GUI's choice gets.
void place() {
    using P = app::Pano360Packing;
    app::Pano360Layout l, strict;
    app::pano360_detect(2, 4096, 1344, kGoPro, strict);
    expect(app::pano360_place(P::Eac, 4096, 1344, kGoPro, l) && l == strict,
           "a cube map that fits is placed as detected");
    expect(app::pano360_place(P::Eac, 4000, 1000, kGoPro, l) && l.face == 1000 && l.strip == 500,
           "a cube map past the strip ceiling is still placed");
    expect(!app::pano360_place(P::Eac, 3840, 1920, {}, l), "but never under three faces wide");
    const app::Pano360Meta max2{"EACO", {48, 2016, 2016, 48}};
    expect(app::pano360_place(P::Sphere, 5952, 1920, max2, l) && l.sphere() && l.face == 984 &&
               l.margin == 1008,
           "a panorama pair takes PMOD's padding");
    expect(app::pano360_place(P::Sphere, 2272, 736, {}, l) && l.face == 368 && l.margin == 400,
           "untagged, a 2:1 panorama as tall as the track");
    expect(app::pano360_detect(2, 5952, 1920, max2, l) && !l.sphere(),
           "a MAX 2's shape is read as the cube map it is, whatever PMOD says");
    // A panorama on taller tracks than it fills: the rows above and below it are no direction.
    app::pano360_place(P::Sphere, 1000, 1000, {}, l);
    float d[3];
    expect(!app::pano360_direction(l, 0, 500, 10, d) && app::pano360_direction(l, 0, 500, 500, d),
           "rows past a panorama's poles have no direction");
}

void choose() {
    using R = app::Pano360Read;
    using P = app::Pano360Packing;
    app::Pano360Fit max;
    app::pano360_detect(2, 4096, 1344, kGoPro, max.found);
    app::pano360_place(P::Eac, 4096, 1344, kGoPro, max.eac);
    app::pano360_place(P::Sphere, 4096, 1344, kGoPro, max.sphere);
    expect(max.chosen(R::Auto) == max.found, "auto keeps the probe's");
    expect(max.chosen(R::Sphere).sphere() && max.chosen(R::Eac) == max.eac, "asked, either packing");
    expect(max.chosen(R::Eac, 2).lenses == 2 && max.chosen(R::Sphere, 1).lenses == 1,
           "lenses asked for apart from the packing");
    app::Pano360Fit repeated = max;
    repeated.found.lenses = 1;
    expect(repeated.chosen(R::Auto).lenses == 1 && repeated.chosen(R::Eac).lenses == 1 &&
               repeated.chosen(R::Auto, app::kBothLenses).lenses == 3,
           "the frames' lenses unless others are asked for");
    app::Pano360Fit wide;   // a 2:1 panorama pair: no room for three faces
    app::pano360_place(P::Sphere, 3840, 1920, {}, wide.sphere);
    wide.found = wide.sphere;
    expect(!wide.fits(R::Eac) && wide.chosen(R::Eac) == wide.found, "no cube map without the room");
    app::Pano360Fit unknown = max;   // tagged, and nothing told the packings apart
    unknown.found = {};
    expect(unknown.chosen(R::Eac).valid() && !unknown.chosen(R::Auto).valid(),
           "an unrecognised .360 is read as the packing asked for");
    expect(!app::Pano360Fit{}.chosen(R::Eac).valid() && app::Pano360Fit{}.fits(R::Sphere),
           "no 360 file has nothing to refuse");
}

// The region a lens set keeps of an equirectangular picture, pixel by pixel,
// against the half of the sphere it should be.
void lens_region() {
    const float kPi = 3.14159265f;
    auto check = [&](float yaw, float pitch, float roll, int lenses, const std::string& what) {
        app::Pano360Layout l;
        app::pano360_detect(2, 4096, 1344, kGoPro, l);
        l.lenses = lenses;
        app::Pano360Options o;
        o.mode = app::Pano360Mode::Equirect;
        o.size = 256;
        o.yaw = yaw, o.pitch = pitch, o.roll = roll;
        const app::Pano360View v = app::pano360_views(l, o)[0];
        const std::optional<app::MaskShape> region = app::equirect_lens_region(v.rot, lenses);
        // Even-odd, as the mask rasterizer fills a path.
        auto inside = [&](float u, float w) {
            const std::vector<float>& p = region->pts;
            bool in = false;
            for (size_t a = 0, b = p.size() - 2; a < p.size(); b = a, a += 2)
                if ((p[a + 1] > w) != (p[b + 1] > w) &&
                    u < (p[b] - p[a]) * (w - p[a + 1]) / (p[b + 1] - p[a + 1]) + p[a])
                    in = !in;
            return in;
        };
        int wrong = 0;
        for (int j = 0; j < 128; j++)
            for (int i = 0; i < 256; i++) {
                const float phi = (2.0f * (i + 0.5f) / 256 - 1) * kPi, th = (2.0f * (j + 0.5f) / 128 - 1) * kPi / 2;
                const float d[3] = {std::cos(th) * std::sin(phi), std::sin(th), std::cos(th) * std::cos(phi)};
                const float z = v.rot[6] * d[0] + v.rot[7] * d[1] + v.rot[8] * d[2];
                if (region && inside((i + 0.5f) / 256, (j + 0.5f) / 128) != app::sphere_lens_kept(lenses, z))
                    wrong++;
            }
        // The edge's pixels may fall either side of it.
        expect(region && wrong < 2 * 256, what + ": " + std::to_string(wrong) + " pixels off");
    };
    check(0, 0, 0, 1, "front lens, level");
    check(0, 0, 0, 2, "back lens, level");
    check(120, 0, 0, 1, "front lens turned across the seam");
    check(0, 30, 0, 1, "front lens pitched");
    check(40, -25, 180, 2, "back lens, inverted and turned");
    float rot[9] = {1, 0, 0, 0, 1, 0, 0, 0, 1};
    expect(!app::equirect_lens_region(rot, app::kBothLenses), "both lenses leave nothing to cut");
}

void lenses() {
    app::Pano360Layout l;
    app::pano360_detect(2, 4096, 1344, kGoPro, l);
    app::Pano360Layout pair;
    app::pano360_place(app::Pano360Packing::Sphere, 3840, 1920, {}, pair);
    app::Pano360Options o;
    o.mode = app::Pano360Mode::Faces;
    o.size = 256;
    expect(app::pano360_views(l, o).size() == 10, "cubemap, both lenses: ten views");
    expect(app::pano360_views(pair, o).size() == 6, "panorama pair, both lenses: six views");
    for (int mask = 1; mask <= 2; mask++) {
        pair.lenses = mask;
        expect(app::pano360_views(pair, o).size() == 3,
               std::string(mask == 1 ? "front" : "back") + " lens: three panorama-pair views");
        l.lenses = mask;
        const std::vector<app::Pano360View> v = app::pano360_views(l, o);
        bool facing = v.size() == 5;
        for (const app::Pano360View& view : v)
            facing = facing && (view.rot[8] > 0) == (mask == 1);   // its axis's z
        expect(facing && v[0].dir == (mask == 1 ? "cam0" : "cam5"),
               std::string(mask == 1 ? "front" : "back") + " lens: five views on its side, its folders kept");
    }
    l.lenses = 1;
    float d[3];
    expect(app::pano360_direction(l, 0, 2000, 600, d) && !app::pano360_direction(l, 0, 100, 600, d),
           "the half face of a lens not read has no direction");
    o.mode = app::Pano360Mode::Equirect;
    o.size = 64;
    app::Pano360Remap m;
    app::pano360_remap(l, app::pano360_views(l, o)[0], m);
    const size_t row = 16 * 64;
    expect(m.x[row + 32] >= 0 && m.x[row + 1] < 0, "a panorama reads the front, not the back");
    std::vector<uint8_t> canvas((size_t)l.canvasW() * l.canvasH() * 3, 200), out((size_t)64 * 32 * 3);
    app::pano360_apply(m, canvas.data(), l.canvasW(), l.canvasH(), 1, out.data());
    expect(out[(row + 32) * 3] == 200 && out[(row + 1) * 3] == 0, "... and leaves the back black");
}

}  // namespace

// Two equidistant lenses back to back: f 500 on 2000 px squares, the second
// turned 180 degrees about y, as every dual fisheye's calibration says.
std::vector<sfm::LensCalibration> fisheye_lenses() {
    std::vector<sfm::LensCalibration> out(2);
    for (int k = 0; k < 2; k++) {
        sfm::LensCalibration& l = out[(size_t)k];
        l.form = sfm::LensForm::ThetaPoly;
        l.fx = l.fy = 500;
        l.cx = l.cy = 999.5;
        l.width = l.height = 2000;
        l.track = k;
        l.has_pose = true;
        if (k == 1) {
            const double R[9] = {-1, 0, 0, 0, 1, 0, 0, 0, -1};
            std::copy(R, R + 9, l.rig_from_cam);
        }
    }
    return out;
}

void stitch() {
    const std::vector<sfm::LensCalibration> lenses = fisheye_lenses();
    app::Pano360Layout l;
    expect(app::pano360_fisheye(lenses, {{2000, 2000}, {2000, 2000}}, l) && l.is_fisheye() &&
               !l.packed && l.canvasW() == 4000 && l.face == 785 && app::pano360_needs_track1(l),
           "stitch: two tracks, a quarter turn 785 px");
    app::Pano360Layout side, stacked, bad;
    expect(app::pano360_fisheye(lenses, {{4000, 2000}}, side) && side.packed &&
               side.fisheye[1].x == 2000 && !app::pano360_needs_track1(side) &&
               app::pano360_fisheye(lenses, {{2000, 4000}}, stacked) && stacked.fisheye[1].y == 2000 &&
               !app::pano360_fisheye(lenses, {{1920, 1920}, {1920, 1920}}, bad),
           "stitch: one track side by side or stacked; tracks of another size refused");

    // Every direction reads back from where it is read.
    int worst = 0, n = 0;
    for (int i = 0; i < 400; i++) {
        const float a = 0.37f * i, b = 0.11f * i;
        float d[3] = {std::cos(a) * std::cos(b), std::sin(b), std::sin(a) * std::cos(b)};
        int row = 0;
        float tx = 0, ty = 0, back[3];
        app::pano360_source(l, d[0], d[1], d[2], row, tx, ty);
        if (tx < 0 || !app::pano360_direction(l, row, tx, ty, back)) {
            worst = std::max(worst, 1000);
            continue;
        }
        // The chord, in micro-radians: acos of a float dot cannot see one.
        const float c = std::hypot(std::hypot(d[0] - back[0], d[1] - back[1]), d[2] - back[2]);
        worst = std::max(worst, (int)std::lround(c * 1e6f));
        n++;
    }
    expect(n == 400 && worst <= 20,
           "stitch: " + std::to_string(n) + " of 400 directions to a track pixel and back, worst " +
               std::to_string(worst) + " microradians");

    // Lens 0 all 100, lens 1 all 200: each axis reads its own, the seam both.
    std::vector<uint8_t> canvas((size_t)l.canvasW() * l.canvasH() * 3);
    for (int y = 0; y < l.canvasH(); y++)
        for (int x = 0; x < l.canvasW(); x++)
            for (int c = 0; c < 3; c++) canvas[((size_t)y * l.canvasW() + x) * 3 + c] = x < 2000 ? 100 : 200;
    app::Pano360Options o;
    o.mode = app::Pano360Mode::Equirect;
    o.size = 720;
    auto run = [&](const app::Pano360Layout& lay, int x, int y) {
        app::Pano360Remap m;
        app::pano360_remap(lay, app::pano360_views(lay, o)[0], m);
        std::vector<uint8_t> out((size_t)m.width * m.height * 3);
        app::pano360_apply(m, canvas.data(), lay.canvasW(), lay.canvasH(), 1, out.data());
        return std::make_pair((int)out[((size_t)y * m.width + x) * 3], m.blend.size());
    };
    // Columns 360 and 0 face +z and -z; 180 is half a pixel off the seam.
    const auto front = run(l, 360, 180), back = run(l, 0, 180), seam = run(l, 180, 180);
    expect(front.first == 100 && back.first == 200 && std::abs(seam.first - 150) <= 3 &&
               seam.second > 0,
           "stitch: front " + std::to_string(front.first) + ", back " + std::to_string(back.first) +
               ", seam " + std::to_string(seam.first) + " over " + std::to_string(seam.second) + " px");
    app::Pano360Layout one = l;
    one.lenses = 1;
    const auto off = run(one, 0, 180), on = run(one, 360, 180);
    expect(off.first == 0 && on.first == 100 && off.second == 0,
           "stitch: a lens off is black and blends nothing");

    // A drone's up is its sky lens's axis: the panorama's top row looks along it.
    std::vector<sfm::LensCalibration> drone = lenses;
    for (sfm::LensCalibration& c : drone) c.rig_up[2] = 1;
    app::Pano360Layout d;
    app::pano360_fisheye(drone, {{2000, 2000}, {2000, 2000}}, d);
    const app::Pano360View v = app::pano360_views(d, o)[0];
    expect(v.rot[1] * 0 - v.rot[7] > 0.999f, "stitch: a stated up is the panorama's top");
    o.mode = app::Pano360Mode::Faces;
    o.size = 0;
    const std::vector<app::Pano360View> faces = app::pano360_views(l, o);
    expect(faces.size() == 10 && faces[0].rot[8] > 0.999f && faces[5].rot[8] < -0.999f &&
               faces[5].dir == "cam5",
           "stitch: five faces per lens, each lens's first on its axis");
}

int main() {
    // Shape alone, every mode met so far: a MAX, a MAX 2 at 5.6K and at 8K.
    detect(4096, 1344, kGoPro, 1344, 32, "MAX 5.6K");
    detect(2272, 736, {}, 736, 32, "MAX 3K, untagged");
    detect(5952, 1920, kGoPro, 1920, 96, "MAX 2 8K high");
    detect(5888, 1920, kGoPro, 1920, 64, "MAX 2 8K standard");

    app::Pano360Layout l;
    expect(!app::pano360_detect(2, 2880, 2880, {}, l), "two square fisheyes are no packing");
    expect(!app::pano360_detect(2, 3840, 3840, kGoPro, l), "nor when tagged");
    expect(!app::pano360_detect(1, 4096, 1344, kGoPro, l), "one track is no packing");
    expect(app::pano360_unsupported(2, 4000, 1000, kGoPro),
           "a tagged shape nothing places is unsupported");
    expect(!app::pano360_unsupported(2, 4000, 1000, {}), "an untagged one is ordinary");

    settle(5952, 1920, "8K high");
    settle(5888, 1920, "8K standard");
    place();
    choose();
    lenses();
    lens_region();
    stitch();

    std::printf(g_failures ? "\n%d FAILED\n" : "\nall passed\n", g_failures);
    return g_failures ? 1 : 0;
}
