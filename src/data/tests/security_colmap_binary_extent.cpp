#include "core/ColmapBinaryExtent.h"
#include "data/DatasetParser.h"
#include "sfm/core/Model.h"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <streambuf>

namespace fs = std::filesystem;
using namespace spirula::colmap_binary;

namespace {

void check(bool ok, const char* label) {
    if (!ok) throw std::runtime_error(label);
    std::printf("PASS: %s\n", label);
}

template<class F> bool rejects(F operation) {
    try {
        operation();
    } catch (const std::runtime_error&) {
        return true;
    }
    return false;
}

struct CountingInput : std::streambuf {
    std::streamsize available;
    std::streamsize read = 0;

    explicit CountingInput(std::streamsize bytes) : available(bytes) {}

    std::streamsize xsgetn(char* out, std::streamsize n) override {
        const auto count = std::min(n, available);
        std::memset(out, 0, static_cast<size_t>(count));
        available -= count;
        read += count;
        return count;
    }
};

void scalar_budget() {
    CountingInput source(3);
    std::istream f(&source);
    ByteBudget budget("bounded stream", 4);
    check(rejects([&] { (void)sfm::detail::rd<uint32_t>(f, budget); }) && source.read == 3,
          "SfM scalar rejects a short read from a bounded source");

    CountingInput unused(1);
    std::istream name(&unused);
    ByteBudget name_budget("bounded stream", 8);
    check(rejects([&] { (void)sfm::detail::rd<char>(name, name_budget, 8); }) && unused.read == 0,
          "SfM terminator read leaves the observation count intact");
}

bool extent_inventory() {
    enum Op { Check, Allocate, Skip };
    struct Case {
        const char* label;
        Op operation;
        uint64_t count, width, span, tail;
    };
    const Case cases[] = {
        {"camera table", Check, 2, kCameraMinBytes, 80, 0},
        {"image table", Check, 2, kImageMinBytes, 146, 0},
        {"SfM point table", Check, 2, kPointMinBytes, 102, 0},
        {"SfM camera parameters", Check, 4, sizeof(double), 32, 40},
        {"image name terminator", Check, 1, 1, 1, 81},
        {"dataset camera parameter allocation", Allocate, 4, sizeof(double), 32, 40},
        {"dataset point reservation", Allocate, 2, kPointMinBytes, 102, 0},
        {"SfM observation allocation", Allocate, 2, kObservationBytes, 48, 73},
        {"SfM track allocation", Allocate, 2, kTrackEntryBytes, 16, 51},
        {"dataset observation skip with sibling", Skip, 2, kObservationBytes, 48, 73},
        {"dataset track skip with sibling", Skip, 2, kTrackEntryBytes, 16, 51},
        {"dataset final observation skip", Skip, 1, kObservationBytes, 24, 0},
        {"dataset final track skip", Skip, 1, kTrackEntryBytes, 8, 0},
    };
    bool passed = true;
    for (const auto& c : cases) {
        unsigned calls = 0;
        uint64_t forwarded = 0;
        auto count = [&](uint64_t amount) { ++calls; forwarded = amount; };
        auto apply = [&](ByteBudget& budget) {
            switch (c.operation) {
                case Check: budget.require(c.count, c.width, c.tail); break;
                case Allocate: budget.allocate(c.count, c.width, c.tail, count); break;
                case Skip: budget.skip(c.count, c.width, c.tail, count); break;
            }
        };
        ByteBudget exact("record inventory", c.span + c.tail + 8);
        exact.take(8);
        apply(exact);
        const bool exact_fit = calls == (c.operation == Check ? 0u : 1u) &&
            forwarded == (c.operation == Skip ? c.span : c.operation == Allocate ? c.count : 0) &&
            exact.remaining() == (c.operation == Skip ? c.tail : c.span + c.tail);

        calls = 0;
        ByteBudget short_by_one("record inventory", c.span + c.tail + 7);
        short_by_one.take(8);
        const bool rejected = rejects([&] { apply(short_by_one); });
        const bool untouched = calls == 0 && short_by_one.remaining() == c.span + c.tail - 1;
        const bool ok = exact_fit && rejected && untouched;
        std::printf("%s: %s (short extent: %s, %u side-effect calls)\n",
                    ok ? "PASS" : "FAIL", c.label, rejected ? "rejected" : "accepted", calls);
        passed &= ok;
    }
    return passed;
}

struct Scratch {
    fs::path dir = fs::current_path() / ("wp48-colmap-" + std::to_string(
        static_cast<long long>(std::chrono::steady_clock::now().time_since_epoch().count())));

    Scratch() {
        if (!fs::create_directory(dir)) throw std::runtime_error("cannot create test fixture directory");
        std::printf("Fixture directory (removed on exit): %s\n", dir.filename().string().c_str());
    }
    ~Scratch() { std::error_code ec; fs::remove_all(dir, ec); }
};

void real_readers() {
    Scratch scratch;
    const std::string dir = scratch.dir.string();
    sfm::Reconstruction model;
    model.writeBinary(dir);
    auto read = sfm::Reconstruction::readBinary(dir);
    check(read.cameras.empty() && read.images.empty() && read.points3D.empty() &&
          read_cameras_binary(dir).empty() && read_images_binary(dir).empty() &&
          read_points3D_binary(dir).num() == 0, "both readers accept zero-count tables");

    model.cameras[7] = sfm::Camera::defaultFor(7, 800, 400, 0, sfm::CamModel::Equirect);
    auto add_image = [&](uint32_t id, const char* name, size_t count) {
        auto& image = model.images[id];
        image.id = id;
        image.camera_id = 7;
        image.name = name;
        image.registered = true;
        image.points2D.resize(count, {400, 200});
        image.point3D_ids.resize(count, sfm::kInvalidPoint3D);
        image.point3D_ids.back() = 42;
    };
    // The second name splits at 4096 bytes; its observations cross the next window.
    add_image(11, "first-one.jpg", 164);
    add_image(12, "second.jpg", 171);
    add_image(13, "last.jpg", 1);
    auto& point = model.points3D[42];
    point.xyz = {0, 0, 3};
    point.rgb[1] = 42;
    point.error = 0.5;
    point.track = {{11, 163}, {12, 170}, {13, 0}};
    model.points3D[43].xyz = {0, 1, 3};
    model.writeBinary(dir);

    const auto cams = read_cameras_binary(dir);
    const auto images = read_images_binary(dir);
    const auto points = read_points3D_binary(dir);
    check(cams.at(7).params == std::vector<double>{800, 400} &&
          images.size() == 3 && images.at(12).name == "second.jpg" && images.at(13).name == "last.jpg" &&
          points.xyz == std::vector<double>{0, 0, 3, 0, 1, 3} && points.rgb.at(1) == 42,
          "dataset reader preserves records through read-ahead, seeks and exact EOF");

    read = sfm::Reconstruction::readBinary(dir);
    check(read.cameras.at(7).model == sfm::CamModel::Equirect &&
          read.images.at(12).points2D.at(170).y == 200 &&
          read.images.at(13).point3D_ids.at(0) == 42 &&
          read.points3D.at(42).error == 0.5 && read.points3D.at(42).track.at(1).point2D_idx == 170 &&
          read.points3D.at(43).track.empty(),
          "SfM reader preserves observations and tracks through exact EOF");

    const fs::path custom = scratch.dir / "custom";
    fs::create_directory(custom);
    model.writeBinary(custom.string());
    for (const char* name : {"cameras.bin", "images.bin", "points3D.bin"})
        fs::remove(scratch.dir / name);
    DatasetParserConfig cfg;
    cfg.require_image_files = false;
    cfg.seed_pointcloud = "custom";
    check(parse_dataset(dir, cfg, {}).num_cameras == 3,
          "auto-detection uses the explicitly selected seed model");

    const fs::path sparse = scratch.dir / "sparse";
    fs::create_directories(sparse / "0");
    fs::rename(custom, sparse / "1");
    fs::create_directory(sparse / "0" / "cameras.bin");
    fs::copy_file(sparse / "1" / "images.bin", sparse / "0" / "images.bin");
    check(fs::path(find_colmap_model(dir, {}, nullptr)) == sparse / "1",
          "directory placeholders do not count as reconstruction tables");
}

} // namespace

int main() {
    try {
        scalar_budget();
        if (!extent_inventory()) return 1;
        real_readers();
        return 0;
    } catch (const std::exception& e) {
        std::fprintf(stderr, "FAIL: %s\n", e.what());
        return 1;
    }
}
