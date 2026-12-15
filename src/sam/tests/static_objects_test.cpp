// What stays put leaves the mask: sfm::static_points over a small model and
// sam::drop_static over drawn masks. No checkpoint, no device.

#include "sam/Masking.h"
#include "sfm/core/StaticPoints.h"

#include <cstdio>
#include <string>
#include <vector>

namespace {

int g_failures = 0;

void check(bool ok, const std::string& what) {
    std::printf("  %-4s %s\n", ok ? "ok" : "FAIL", what.c_str());
    if (!ok) ++g_failures;
}

constexpr int kWidth = 200, kHeight = 100;

// A solid rectangle, corners included.
sam::Detection rect(int x0, int y0, int x1, int y1) {
    sam::Detection d;
    d.mask.width = kWidth;
    d.mask.height = kHeight;
    d.mask.data.assign((size_t)kWidth * kHeight, 0);
    for (int y = y0; y <= y1; ++y)
        for (int x = x0; x <= x1; ++x) d.mask.data[(size_t)y * kWidth + x] = 255;
    return d;
}

// `n` points spread over the middle of a 40 x 40 square at (x0, y0).
void add_points(std::vector<sam::Point>& out, int x0, int y0, int n) {
    for (int i = 0; i < n; ++i)
        out.push_back({(x0 + 10 + i % 20 + 0.5f) / kWidth, (y0 + 10 + i / 20 + 0.5f) / kHeight});
}

size_t dropped(std::vector<sam::Detection> detections, const std::vector<sam::Point>& points) {
    sam::Result r;
    r.detections = std::move(detections);
    return sam::drop_static(r, points, kWidth, kHeight);
}

void test_drop() {
    std::printf("drop_static\n");
    const sam::Detection statue = rect(20, 20, 59, 59), person = rect(120, 20, 159, 59);
    std::vector<sam::Point> points;
    add_points(points, 20, 20, 60);
    add_points(points, 120, 20, 9);

    sam::Result r;
    r.detections = {statue, person};
    check(sam::drop_static(r, points, kWidth, kHeight) == 1, "one of two goes");
    check(r.detections.size() == 1 && r.detections[0].mask.data == person.mask.data,
          "the person with nine points stays masked");

    // A point on the outline may belong to the wall behind a person.
    std::vector<sam::Point> outline;
    for (int i = 0; i < 40; ++i) outline.push_back({(120.5f + i) / kWidth, 20.5f / kHeight});
    check(dropped({person}, outline) == 0, "points on the outline do not count");

    // At the picture's border the object goes on, so its points are inside.
    std::vector<sam::Point> border;
    for (int i = 0; i < 30; ++i) border.push_back({(25.5f + i) / kWidth, 0.5f / kHeight});
    check(dropped({rect(20, 0, 59, 39)}, border) == 1, "the picture's border is no outline");

    // 25 points on a large detection in a picture full of points elsewhere.
    std::vector<sam::Point> sparse;
    add_points(sparse, 20, 20, 25);
    for (int y = 0; y < kHeight; ++y)
        for (int x = 160; x < kWidth; ++x) sparse.push_back({(x + 0.5f) / kWidth, (y + 0.5f) / kHeight});
    check(dropped({rect(0, 0, 119, 99)}, sparse) == 0, "far fewer points than around it: stays masked");

    check(dropped({}, points) == 0 && dropped({statue}, {}) == 0, "nothing to judge, nothing to judge by");
}

void add_image(sfm::Reconstruction& m, uint32_t id, const std::string& name) {
    sfm::Image image;
    image.id = id;
    image.camera_id = 1;
    image.name = name;
    image.registered = true;
    m.images[id] = image;
}

// A point seen at (20, 50) of each of `images`.
void add_point(sfm::Reconstruction& m, uint64_t id, const std::vector<uint32_t>& images) {
    sfm::Point3D p;
    for (uint32_t image : images) {
        auto& seen = m.images[image];
        p.track.push_back({image, (uint32_t)seen.points2D.size()});
        seen.points2D.push_back({20, 50});
        seen.point3D_ids.push_back(id);
    }
    m.points3D[id] = p;
}

void test_points() {
    std::printf("static_points\n");
    check(sfm::sequence_place("cam0/clip_000123.jpg") ==
              std::make_pair(std::string("cam0/clip_"), (uint64_t)123), "a frame's sequence and number");
    check(sfm::sequence_place("a.b/frame7").first == "a.b/frame", "a dot in the folder is no extension");
    check(sfm::sequence_place("statue.png").second == 0, "a name without a number");

    sfm::Reconstruction m;
    sfm::Camera camera;
    camera.id = 1;
    camera.width = kWidth;
    camera.height = kHeight;
    m.cameras[1] = camera;
    // File numbers 10 apart, unpadded: the order is by number, not by letter.
    for (uint32_t i = 0; i < 30; ++i) add_image(m, i + 1, "a/" + std::to_string(i * 10) + ".jpg");
    for (uint32_t i = 0; i < 4; ++i) add_image(m, 101 + i, "b/" + std::to_string(i) + ".jpg");
    add_point(m, 1, {1, 5, 10, 21});          // 20 places apart
    add_point(m, 2, {1, 2, 3, 20});           // 19
    add_point(m, 3, {1, 15, 30});             // three images
    add_point(m, 4, {1, 2, 101, 102, 103});   // two sequences, short in each
    add_point(m, 5, {1, 1, 1, 30});           // the same image three times

    const auto points = sfm::static_points(m);
    check(points.at("a/0.jpg").size() == 1, "only the long track stays put");
    check(points.at("a/200.jpg").size() == 1 && points.at("a/190.jpg").empty(), "20 places are enough, 19 are not");
    check(points.at("b/0.jpg").empty(), "two short sequences prove nothing");
    const sfm::Vec2 p = points.at("a/0.jpg")[0];
    check(p.x == 0.1 && p.y == 0.5, "in shares of width and height");
}

}  // namespace

int main() {
    test_drop();
    test_points();
    std::printf(g_failures ? "FAILED: %d\n" : "all ok\n", g_failures);
    return g_failures ? 1 : 0;
}
