// sky_prior_test -- the skybox's start from the photos: five solid-coloured
// photos facing five ways land on their own directions, and the way no photo
// looks stays unseen and takes the mean. Host only, in a temp directory.

#include "core/CameraModel.h"
#include "core/ColorSpace.h"
#include "data/DatasetParser.h"
#include "data/SkyCache.h"
#include "data/SkyPrior.h"

#include "external/stb_image_write.h"

#include <atomic>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

using Stage = skyprior::Params::Stage;

int g_failures = 0;

void check(bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    if (!ok) g_failures++;
}

struct Face {
    const char* name;
    float forward[3], up[3];
    unsigned char rgb[3];
};

// The last is held out.
const Face kFaces[6] = {{"+X", {1, 0, 0}, {0, 1, 0}, {200, 60, 60}},
                        {"-X", {-1, 0, 0}, {0, 1, 0}, {60, 200, 60}},
                        {"+Y", {0, 1, 0}, {0, 0, 1}, {60, 60, 200}},
                        {"+Z", {0, 0, 1}, {0, 1, 0}, {200, 200, 60}},
                        {"-Z", {0, 0, -1}, {0, 1, 0}, {60, 200, 200}},
                        {"-Y", {0, -1, 0}, {0, 0, 1}, {255, 0, 255}}};

// Eight level photos round the compass, blue above 10 degrees and brown below,
// outnumbered two to one by all-brown ones, as a building's inside would be.
// `spoil` paints the bottom quarter magenta; `mask` writes a mask file for it.
struct Scene { ParsedDataset ds; fs::path dir; };
Scene skyline_scene(const char* name, bool spoil, int mask) {
    constexpr int S = 96;
    Scene s;
    s.dir = fs::temp_directory_path() / name;
    fs::create_directories(s.dir);
    for (int n = 0; n < 24; ++n) {
        const bool outside = n < 8;
        const double yaw = 2 * 3.14159265358979 * (n % 8) / 8;
        const double w[3] = {std::sin(yaw), 0, -std::cos(yaw)}, r[3] = {std::cos(yaw), 0, std::sin(yaw)};
        std::vector<unsigned char> px, mk;
        for (int y = 0; y < S; ++y)
            for (int x = 0; x < S; ++x) {
                const double u = (x + .5) / (S / 2.) - 1, v = 1 - (y + .5) / (S / 2.);
                const bool sky = outside && v / std::sqrt(1 + u * u + v * v) > std::sin(10 * 3.14159265358979 / 180);
                const bool bad = spoil && y >= S * 3 / 4;
                const unsigned char c[3][3] = {{110, 70, 40}, {90, 140, 230}, {255, 0, 255}};
                px.insert(px.end(), c[bad ? 2 : sky], c[bad ? 2 : sky] + 3);
                mk.push_back(bad ? 0 : sky && mask == 2 ? 180 : 255);
            }
        const std::string file = (s.dir / (std::to_string(n) + ".png")).string();
        stbi_write_png(file.c_str(), S, S, 3, px.data(), 3 * S);
        std::string mfile;
        if (mask) {
            mfile = (s.dir / ("mask" + std::to_string(n) + ".png")).string();
            stbi_write_png(mfile.c_str(), S, S, 1, mk.data(), S);
        }
        ParsedDataset& d = s.ds;
        d.train_indices.push_back(d.num_cameras++);
        d.image_filenames.push_back(file);
        d.mask_filenames.push_back(mfile);
        d.camera_models.push_back((int32_t)CameraModelType::PINHOLE);
        d.camera_distortions.push_back((int32_t)CameraDistortionType::None);
        d.widths.push_back(S);
        d.heights.push_back(S);
        d.intrins.insert(d.intrins.end(), 4, S / 2.0f);
        d.dist_coeffs.insert(d.dist_coeffs.end(), 8, 0.0f);
        for (int k = 0; k < 3; ++k)
            for (double v : {r[k], k == 1 ? 1.0 : 0.0, -w[k], outside ? 0.1 * n * (k == 0) : 5.0 + 0.1 * n}) d.c2w.push_back((float)v);
    }
    return s;
}

// The colour of `r` at an elevation, averaged round the compass; 0..255.
std::vector<double> at_height(const skyprior::Result& r, double degrees) {
    std::vector<double> c(3, 0.0);
    const double e = degrees * 3.14159265358979 / 180;
    for (int k = 0; k < 16; ++k) {
        const double a = 2 * 3.14159265358979 * k / 16;
        const float d[3] = {(float)(std::cos(e) * std::sin(a)), (float)std::sin(e), (float)(std::cos(e) * std::cos(a))};
        const std::vector<float> v = skyprior::colors_along(r, d, 1, (int)colorspace::Transfer::Srgb, false);
        for (size_t q = 0; q < 3; ++q) c[q] += (v[q] + 0.5) * 255 / 16;
    }
    return c;
}

void check_sky_first() {
    skyprior::Params p;
    p.face = 64;
    p.shrink = 1;
    p.width = 256;
    p.vignette = false;
    auto blue = [](const uint8_t* px, int w, int h, std::vector<uint8_t>& sky) {
        sky.assign((size_t)w * h, 0);
        for (size_t i = 0; i < sky.size(); ++i) sky[i] = px[i * 4 + 2] > 200 && px[i * 4] < 120;
        return true;
    };
    auto near_sky = [](const std::vector<double>& c) {
        return std::abs(c[0] - 90) < 12 && std::abs(c[1] - 140) < 12 && std::abs(c[2] - 230) < 12;
    };
    auto near_wall = [](const std::vector<double>& c) {
        return std::abs(c[0] - 110) < 12 && std::abs(c[1] - 70) < 12 && std::abs(c[2] - 40) < 12;
    };
    const Scene s = skyline_scene("spirula_sky_first_test", false, 0);
    const skyprior::Result plain = skyprior::build(s.ds, s.dir.string(), p);
    check(!near_sky(at_height(plain, 30)) && plain.sky_seen == 0, "untold, the many brown photos hide the sky");
    p.find_sky = blue;
    const skyprior::Result first = skyprior::build(s.ds, s.dir.string(), p);
    check(near_sky(at_height(first, 32)), "told apart, the sky comes first");
    check(near_sky(at_height(first, 88)), "sky no photo reaches is predicted");
    check(near_wall(at_height(first, -30)), "below it the rest stays");
    check(near_wall(at_height(first, -88)), "the ground no photo reaches takes the rest's average, not the sky's");
    p.lower = 0;
    check(!near_sky(at_height(skyprior::build(s.ds, s.dir.string(), p), 6)), "the sky starts where photos show it");
    p.lower = 1;
    check(near_sky(at_height(skyprior::build(s.ds, s.dir.string(), p), 6)), "or lower, behind what hides it");
    p.lower = 0.5;
    check(first.sky_found == 8 && first.sky_searched == 24 && first.images == 24, "searches each photo once, finds sky in 8");
    p.find_sky = [](const uint8_t*, int, int, std::vector<uint8_t>&) { return false; };
    check(skyprior::build(s.ds, s.dir.string(), p).rgb == plain.rgb, "a finder that fails leaves the plain map");
    int asked = 0;
    p.sky_photos = 5;
    p.find_sky = [&](const uint8_t* px, int w, int h, std::vector<uint8_t>& sky) { ++asked; return blue(px, w, h, sky); };
    skyprior::build(s.ds, s.dir.string(), p);
    check(asked == 5, "searches no more photos than allowed");
    std::vector<std::array<int, 3>> steps;
    p.progress = [&](Stage stage, int done, int total) {
        static std::mutex m;
        std::lock_guard<std::mutex> hold(m);
        steps.push_back({(int)stage, done, total});
        return true;
    };
    skyprior::build(s.ds, s.dir.string(), p);
    int most[2] = {}, starts = 0;
    bool fixed = true;
    for (const auto& [stage, done, total] : steps) {
        const bool more = stage == (int)Stage::More;
        fixed = fixed && (more || stage == (int)Stage::Search) && total == (more ? 19 : 5) && done <= total;
        starts += done == 0;
        most[more] = std::max(most[more], done);
    }
    check(fixed && starts == 2 && most[0] == 5 && most[1] == 19, "the search and the rest each count to their own total");
    p.sky_photos = 350;
    asked = 0;
    p.progress = [](Stage, int done, int) { return done < 3; };
    check(skyprior::build(s.ds, s.dir.string(), p).rgb.empty() && asked < 24, "skipping ends the search for sky");
    p.progress = nullptr;
    p.find_sky = nullptr;

    // 0 ignored, 180 background, 255 kept.
    p.mask_class = [](uint8_t v) -> uint8_t { return v >= 251 ? 1 : v >= 128 ? 2 : 0; };
    const Scene ig = skyline_scene("spirula_sky_ignored_test", true, 1);
    const std::vector<double> low = at_height(skyprior::build(ig.ds, ig.dir.string(), p), -30);
    check(near_wall(low), "ignored pixels stay out of the map");
    skyprior::Params unread = p;
    unread.mask_class = nullptr;
    check(!near_wall(at_height(skyprior::build(ig.ds, ig.dir.string(), unread), -30)), "and would show if they did not");
    const Scene seg = skyline_scene("spirula_sky_segment_test", true, 2);
    const skyprior::Result marked = skyprior::build(seg.ds, seg.dir.string(), p);
    check(near_sky(at_height(marked, 32)) && near_sky(at_height(marked, 88)) && near_wall(at_height(marked, -30)),
          "background marked in masks is the sky");
    for (const Scene* x : {&s, &ig, &seg}) fs::remove_all(x->dir);
}

// A map is found again only for the very same inputs.
void check_cache() {
    skyprior::Params p;
    p.face = 32;
    p.width = 128;
    p.shrink = 1;
    p.vignette = false;
    p.mask_class = [](uint8_t v) -> uint8_t { return v > 127; };
    Scene s = skyline_scene("spirula_sky_cache_test", false, 1);
    ParsedDataset& ds = s.ds;
    const std::string k = skycache::key(ds, s.dir, p, "m");
    check(k == skycache::key(ds, s.dir, p, "m"), "the same inputs give the same key");
    skyprior::Result got;
    check(!skycache::load(s.dir, k, got) && got.rgb.empty(), "nothing kept, nothing found");
    skyprior::Result r = skyprior::build(ds, s.dir.string(), p);
    r.sky_seen = 0.3;
    const fs::path png = s.dir / "sky_prior.png";
    stbi_write_png(png.string().c_str(), r.width, r.height, 3, r.rgb.data(), 3 * r.width);
    check(skycache::store(s.dir, k, r, png), "a map is kept");
    check(skycache::load(s.dir, k, got) && got.rgb == r.rgb && got.width == r.width && got.height == r.height &&
              got.y_up == r.y_up && got.images == r.images && got.seen == r.seen && got.agreement == r.agreement &&
              got.sky_seen == r.sky_seen,
          "and comes back whole");

    auto differs = [&](const char* what, const std::string& other) {
        check(other != k, std::string("another key: ") + what);
    };
    differs("another masking model", skycache::key(ds, s.dir, p, ""));
    skyprior::Params q = p;
    q.y_up = true;
    differs("another layout", skycache::key(ds, s.dir, q, "m"));
    q = p;
    q.mask_class = [](uint8_t v) -> uint8_t { return v <= 127; };
    differs("masks read the other way", skycache::key(ds, s.dir, q, "m"));
    ParsedDataset d = ds;
    d.train_indices.pop_back();
    differs("a photo held out", skycache::key(d, s.dir, p, "m"));
    d = ds;
    d.c2w[3] += 0.5f;
    differs("a camera moved", skycache::key(d, s.dir, p, "m"));
    d = ds;
    d.intrins[0] *= 1.01f;
    differs("another focal length", skycache::key(d, s.dir, p, "m"));
    const fs::path copy = s.dir / "mask_copy.png";
    fs::copy_file(ds.mask_filenames[0], copy);
    d = ds;
    d.mask_filenames[0] = copy.string();
    check(skycache::key(d, s.dir, p, "m") == k, "a mask written anew is the same mask");
    std::vector<unsigned char> none(96 * 96, 0);
    stbi_write_png(copy.string().c_str(), 96, 96, 1, none.data(), 96);
    differs("a mask edited", skycache::key(d, s.dir, p, "m"));
    fs::last_write_time(ds.image_filenames[0], fs::last_write_time(ds.image_filenames[0]) + std::chrono::seconds(5));
    differs("a photo replaced", skycache::key(ds, s.dir, p, "m"));

    // Sixteen are kept, with the one above; reading one saves it.
    auto fake = [](int n) { return std::string(62, 'a') + (n < 10 ? "0" : "1") + (char)('0' + n % 10); };
    const fs::path dir = skycache::folder(s.dir);
    const auto now = fs::file_time_type::clock::now();
    std::ofstream(dir / "mine.json") << "{}";
    for (int n = 0; n < 15; ++n) {
        skycache::store(s.dir, fake(n), r, png);
        fs::last_write_time(dir / (fake(n) + ".json"), now - std::chrono::hours(20 - n));
    }
    skycache::load(s.dir, fake(0), got);
    skycache::store(s.dir, std::string(64, 'b'), r, png);
    check(fs::exists(dir / (fake(0) + ".png")) && !fs::exists(dir / (fake(1) + ".png")) &&
              !fs::exists(dir / (fake(1) + ".json")) && fs::exists(dir / (fake(14) + ".json")),
          "the longest unused goes first");
    check(fs::exists(dir / "mine.json"), "files it did not write stay");

    skyprior::Result bad;
    std::ofstream(dir / (std::string(64, 'b') + ".png"), std::ios::binary) << "cut short";
    check(!skycache::load(s.dir, std::string(64, 'b'), bad) && bad.rgb.empty(), "a damaged map is not used");
    std::ofstream(dir / (fake(0) + ".json")) << "{";
    check(!skycache::load(s.dir, fake(0), bad), "nor one whose record is damaged");
    fs::remove_all(s.dir);
    check(!skycache::store(s.dir / "gone", k, r, png), "a dataset that cannot be written keeps nothing");
}

}  // namespace

int main() {
    check_cache();
    check_sky_first();
    const fs::path dir = fs::temp_directory_path() / "spirula_sky_prior_test";
    fs::create_directories(dir);
    constexpr int kSize = 96;
    ParsedDataset ds;
    ds.num_cameras = 6;
    ds.train_indices = {0, 1, 2, 3, 4};
    ds.val_indices = {5};
    for (const Face& f : kFaces) {
        std::vector<unsigned char> px;
        for (int i = 0; i < kSize * kSize; ++i) px.insert(px.end(), f.rgb, f.rgb + 3);
        const std::string file = (dir / (std::string("face") + f.name + ".png")).string();
        check(stbi_write_png(file.c_str(), kSize, kSize, 3, px.data(), 3 * kSize) != 0,
              std::string("wrote ") + f.name);
        ds.image_filenames.push_back(file);
        ds.camera_models.push_back((int32_t)CameraModelType::PINHOLE);
        ds.camera_distortions.push_back((int32_t)CameraDistortionType::None);
        ds.widths.push_back(kSize);
        ds.heights.push_back(kSize);
        const float half = kSize / 2.0f;  // 90 degrees across
        for (float v : {half, half, half, half}) ds.intrins.push_back(v);
        ds.dist_coeffs.insert(ds.dist_coeffs.end(), 8, 0.0f);
        // Columns right, up, back.
        const float *w = f.forward, *u = f.up;
        const float r[3] = {w[1] * u[2] - w[2] * u[1], w[2] * u[0] - w[0] * u[2],
                            w[0] * u[1] - w[1] * u[0]};
        for (int k = 0; k < 3; ++k)
            for (float v : {r[k], u[k], -w[k], 0.0f}) ds.c2w.push_back(v);
    }

    skyprior::Params p;
    p.face = 64;
    p.shrink = 1;
    p.width = 256;
    const skyprior::Result r = skyprior::build(ds, dir.string(), p);
    check(r.images == 5 && r.left_out == 0, "read every training photo");
    check(std::fabs(r.seen - 5.0 / 6.0) < 0.03, "five of six ways are seen");

    std::vector<float> dirs;
    for (const Face& f : kFaces) dirs.insert(dirs.end(), f.forward, f.forward + 3);
    dirs.insert(dirs.end(), {0.0f, -1.0f, 0.0f});
    for (const bool linear : {false, true}) {
        const int transfer = (int)colorspace::Transfer::Srgb;
        const std::vector<float> c = skyprior::colors_along(r, dirs.data(), 6, transfer, linear);
        double mean[3] = {};
        for (int k = 0; k < 5; ++k) {
            double worst = 0;
            for (int q = 0; q < 3; ++q) {
                const float want = colorspace::display_to_working(
                    kFaces[k].rgb[q] / 255.0f, (colorspace::Transfer)transfer, linear) - 0.5f;
                worst = std::max(worst, (double)std::fabs(c[3 * k + q] - want));
                mean[q] += c[3 * k + q] / 5.0;
            }
            check(worst < 0.02, std::string(kFaces[k].name) + " keeps its photo's colour, off by " +
                                    std::to_string(worst));
        }
        double off = 0;
        for (int q = 0; q < 3; ++q) off = std::max(off, std::fabs(c[15 + q] - mean[q]));
        check(linear || off < 0.03, "the unseen way takes the training photos' mean, off by " + std::to_string(off));
    }

    // Past +X's lower edge a few of its texels are in reach, but say little.
    const float below = 65 * 3.14159265f / 180;
    const float past[3] = {std::cos(below), -std::sin(below), 0};
    const std::vector<float> thin = skyprior::colors_along(r, past, 1, (int)colorspace::Transfer::Srgb, false);
    double gap = 0;
    for (int q = 0; q < 3; ++q) {
        double mean = 0;
        for (int k = 0; k < 5; ++k) mean += kFaces[k].rgb[q] / 5.0;
        gap = std::max(gap, std::fabs(thin[q] + 0.5 - mean / 255));
    }
    check(gap < 0.05, "a thinly covered way leans to the mean, off by " + std::to_string(gap));

    p.width = 2048;
    p.y_up = true;
    const skyprior::Result up = skyprior::build(ds, dir.string(), p);
    int step = 0;
    for (int y = 1; y < up.height; ++y)
        for (int x = 1; x < up.width; ++x)
            for (int q = 0; q < 3; ++q) {
                const auto at = [&](int i, int j) { return (int)up.rgb[((size_t)j * up.width + i) * 3 + q]; };
                step = std::max({step, std::abs(at(x, y) - at(x - 1, y)), std::abs(at(x, y) - at(x, y - 1))});
            }
    check(step <= 4, "cube faces meet without a seam, largest step " + std::to_string(step));
    for (int q = 0; q < 3; ++q)
        check(std::abs(up.rgb[q] - kFaces[3].rgb[q]) <= 5, "an upright map has native +Z at the top");
    const std::vector<float> a = skyprior::colors_along(r, dirs.data(), 6, 0, false);
    const std::vector<float> b = skyprior::colors_along(up, dirs.data(), 6, 0, false);
    for (size_t k = 0; k < a.size(); ++k)
        check(std::fabs(a[k] - b[k]) < 0.02, "the layout leaves the colours along a direction alone");
    // Four copies of every photo, of which two give each direction its views.
    ParsedDataset many = ds;
    many.train_indices.clear();
    for (int k = 0; k < 20; ++k) many.train_indices.push_back(k % 5);
    p.views = 2;
    const skyprior::Result few = skyprior::build(many, dir.string(), p);
    check(few.images == 10, "reads only the photos needed, " + std::to_string(few.images));
    check(std::fabs(few.seen - up.seen) < 1e-9, "a selection sees as much of the sphere");
    std::atomic<int> last{-1}, total{0}, calls{0};
    p.progress = [&](Stage stage, int done, int n) {
        check(stage == Stage::Read, "without a search there is one stage");
        for (int was = last; was < done && !last.compare_exchange_weak(was, done);) {}
        total = n;
        ++calls;
        return true;
    };
    skyprior::build(many, dir.string(), p);
    check(last == 10 && total == 10 && calls == 11, "counts every photo it reads");
    p.progress = [&](Stage, int done, int) { return done < 3; };
    const skyprior::Result cut = skyprior::build(many, dir.string(), p);
    check(cut.rgb.empty() && cut.images == 0, "gives up when told to");
    p.progress = [&](Stage, int, int) { return false; };
    check(skyprior::build(many, dir.string(), p).rgb.empty(), "gives up before the first photo");
    p.progress = {};
    check(skyprior::build(ParsedDataset{}, "", p).rgb.empty(), "no photos, no map");

    std::error_code ec;
    fs::remove_all(dir, ec);
    std::printf("sky_prior_test: %s\n", g_failures ? "FAILED" : "OK");
    return g_failures ? 1 : 0;
}
