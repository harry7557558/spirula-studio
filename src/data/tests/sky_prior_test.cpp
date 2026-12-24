// sky_prior_test -- the skybox's start from the photos: five solid-coloured
// photos facing five ways land on their own directions, and the way no photo
// looks stays unseen and takes the mean. Host only, in a temp directory.

#include "core/CameraModel.h"
#include "core/ColorSpace.h"
#include "data/DatasetParser.h"
#include "data/SkyPrior.h"

#include "external/stb_image_write.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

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

const Face kFaces[5] = {{"+X", {1, 0, 0}, {0, 1, 0}, {200, 60, 60}},
                        {"-X", {-1, 0, 0}, {0, 1, 0}, {60, 200, 60}},
                        {"+Y", {0, 1, 0}, {0, 0, 1}, {60, 60, 200}},
                        {"+Z", {0, 0, 1}, {0, 1, 0}, {200, 200, 60}},
                        {"-Z", {0, 0, -1}, {0, 1, 0}, {60, 200, 200}}};

}  // namespace

int main() {
    const fs::path dir = fs::temp_directory_path() / "spirula_sky_prior_test";
    fs::create_directories(dir);
    constexpr int kSize = 96;
    ParsedDataset ds;
    ds.num_cameras = 5;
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
    check(r.images == 5 && r.left_out == 0, "read every photo");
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
        check(off < 1e-5, "the unseen way takes the mean");
    }
    check(skyprior::build(ParsedDataset{}, "", p).rgba.empty(), "no photos, no map");

    std::error_code ec;
    fs::remove_all(dir, ec);
    std::printf("sky_prior_test: %s\n", g_failures ? "FAILED" : "OK");
    return g_failures ? 1 : 0;
}
