#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <vector>

#include "sfm/Pipeline.h"
#include "sfm/tests/TestMain.h"

#ifndef _WIN32
#include <unistd.h>
#endif

using namespace sfm;
namespace fs = std::filesystem;

static int pointErrorTest(int, char**) {
    Reconstruction model;
    model.cameras[1] = Camera::defaultFor(1, 800, 600, 100, CamModel::Pinhole);
    model.cameras[2] = Camera::defaultFor(2, 1920, 1920, 300, CamModel::OpenCVFisheye);
    model.cameras[3] = Camera::defaultFor(3, 3600, 1800, 0, CamModel::Equirect);

    auto image = [&](uint32_t id, uint32_t camera, uint64_t point, Vec2 keypoint) {
        Image im;
        im.id = id;
        im.camera_id = camera;
        im.name = "image" + std::to_string(id) + ".png";
        im.registered = true;
        im.pose = {mat3Identity(), {0, 0, 0}};
        im.points2D = {keypoint};
        im.point3D_ids = {point};
        model.images[id] = std::move(im);
    };
    auto point = [&](uint64_t id, Vec3 xyz, std::vector<TrackElement> track) {
        Point3D p;
        p.xyz = xyz;
        p.track = std::move(track);
        model.points3D[id] = std::move(p);
    };

    image(1, 1, 1, {403, 304});
    image(2, 1, 1, {401, 300});
    image(7, 1, 1, {400, 300});
    model.images[7].pose.t = {0, 0, -10};
    point(1, {0, 0, 5}, {{1, 0}, {2, 0}, {7, 0}});
    image(6, 1, 2, {400, 300});
    point(2, {0, 0, -5}, {{6, 0}});
    point(6, {0, 0, 5}, {});
    image(3, 1, 3, {400, 300});
    point(3, {0, 0, 5}, {{3, 0}});
    Vec3 back = {1, 0, -1};
    Vec2 fish = model.cameras[2].project(back);
    image(4, 2, 4, {fish.x + 2, fish.y});
    point(4, back, {{4, 0}});
    Vec2 sphere = model.cameras[3].project(back);
    image(5, 3, 5, {sphere.x + 3, sphere.y});
    point(5, back, {{5, 0}});

    const auto stamp = std::chrono::steady_clock::now().time_since_epoch().count();
    fs::path dir = fs::temp_directory_path() / ("sfm-point-error-test-" + std::to_string(stamp));
    std::vector<Reconstruction> models = {std::move(model)};
    models.push_back(models[0]);
    models[1].images[1].points2D[0] = {400, 300};
    for (auto& reconstruction : models)
        for (auto& [id, sample] : reconstruction.points3D)
            std::fill_n(sample.rgb, 3, (uint8_t)128);
    SfmConfig cfg;
    cfg.point_color = spirula::ImageColor{"Rec.709", true};
    recolorPoints(models, cfg);
    writeModels(models, dir, false, {ModelGauge{}, ModelGauge{}}, nullptr, cfg.point_color);
    Reconstruction output = Reconstruction::readBinary((dir / "0").string());
    Reconstruction second = Reconstruction::readBinary((dir / "1").string());
    std::ifstream gauge(dir / "1" / "gauge.txt");
    std::string contents((std::istreambuf_iterator<char>(gauge)), {});
    gauge.close();

    int fails = 0;
    // A second, smaller result leaves the first one whole beside it.
    auto bytes = [](const fs::path& p) {
        std::ifstream f(p, std::ios::binary);
        return std::string(std::istreambuf_iterator<char>(f), {});
    };
    std::vector<std::pair<fs::path, std::string>> first;
    for (const auto& e : fs::recursive_directory_iterator(dir))
        if (e.is_regular_file())
            first.push_back({e.path().lexically_relative(dir), bytes(e.path())});
    // A move that fails part way leaves every earlier model where it was.
#ifdef _WIN32
    const bool can_block_move = true;
#else
    const bool can_block_move = geteuid() != 0;  // root ignores the permission
#endif
    if (can_block_move) {
#ifdef _WIN32
        std::ifstream held(dir / "1" / "images.bin", std::ios::binary);
#else
        fs::permissions(dir / "1", fs::perms::owner_write, fs::perm_options::remove);
#endif
        std::string error;
        std::vector<Reconstruction> again = models;
        try {
            writeModels(again, dir, false);
        } catch (const std::exception& e) {
            error = e.what();
        }
#ifndef _WIN32
        fs::permissions(dir / "1", fs::perms::owner_write, fs::perm_options::add);
#endif
        for (const auto& [file, content] : first)
            if (bytes(dir / file) != content) {
                std::printf("FAIL: a failed move left %s changed\n", file.string().c_str());
                fails++;
            }
        if (error.find((dir / "models_new").string()) == std::string::npos ||
            error.find("earlier ones in " + dir.string()) == std::string::npos ||
            fs::exists(dir / "models_previous") ||
            !fs::exists(dir / "models_new" / "0" / "images.bin")) {
            std::printf("FAIL: a failed move is rolled back and named: %s\n", error.c_str());
            fails++;
        }
        fs::remove_all(dir / "models_new");
    }
    const fs::path previous = dir / "models_previous";
    std::vector<Reconstruction> fewer = {models[1]};
    writeModels(fewer, dir, false);
    for (const auto& [file, content] : first)
        if (bytes(previous / file) != content) {
            std::printf("FAIL: earlier %s is not kept\n", file.string().c_str());
            fails++;
        }
    if (first.empty() || fs::exists(dir / "1") || !fs::exists(dir / "0" / "images.bin") ||
        fs::exists(dir / "models_new")) {
        std::printf("FAIL: the new model alone is in place\n");
        fails++;
    }
    fs::remove_all(dir);
    if (output.points3D.at(1).rgb[0] != 55 || second.points3D.at(1).rgb[0] != 55 ||
        contents.find("point_gamut Rec.709\npoint_linear 1\n") == std::string::npos) {
        std::printf("FAIL: point colors and output encoding metadata survive export\n");
        fails++;
    }
    auto check = [&](uint64_t id, double expected, const char* label) {
        const double value = output.points3D.at(id).error;
        if (!std::isfinite(value) || std::fabs(value - expected) > 1e-8) {
            std::printf("FAIL: %s: got %.9f, expected %.9f\n", label, value, expected);
            fails++;
        }
    };
    check(1, 3, "mean over two observations");
    check(2, -1, "unknown when every observation is behind the camera");
    check(6, -1, "unknown without observations");
    check(3, 0, "exact reprojection");
    check(4, 2, "fisheye behind the image plane");
    check(5, 3, "equirectangular behind the image plane");
    if (std::fabs(second.points3D.at(1).error - 0.5) > 1e-8) {
        std::printf("FAIL: second reconstruction's mean error\n");
        fails++;
    }
    if (!fails) std::printf("PASS: point reprojection errors survive export\n");
    return fails ? 1 : 0;
}

int main(int argc, char** argv) { return sfmTestMain(argc, argv, pointErrorTest); }
