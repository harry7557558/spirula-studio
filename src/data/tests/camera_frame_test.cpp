// ray_in_frame against its definition -- ray_pixel, then the frame bounds -- bit for bit. The
// pinhole path tests the frame before the lens's validity, which must not change one answer.
#include "data/CameraMath.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <random>

namespace {

bool by_definition(const camhost::Camera& cam, const double ray[3], double px[2]) {
    if (!camhost::ray_pixel(cam, ray, px)) return false;
    if (camhost::full_longitude(cam)) { px[0] = std::fmod(px[0], cam.width); if (px[0] < 0) px[0] += cam.width; }
    const double tol = cam.model == 3 ? 1.0 : 0.0;
    return px[0] >= 0.0 && px[0] <= cam.width && px[1] >= -tol && px[1] <= cam.height + tol;
}

}  // namespace

int main() {
    struct Case { const char* name; int model, tier; float dist[8]; };
    const Case cases[] = {
        {"pinhole", 0, 0, {}},
        {"pinhole, mild OPENCV lens", 0, 1, {-0.0048f, -0.0081f, -0.0013f, 0.00096f}},
        // Strong enough to fold inside the frame, so validity decides some rays the frame accepts.
        {"pinhole, folding OPENCV lens", 0, 1, {-0.9f, 0.3f, 0.02f, -0.03f}},
        {"pinhole, thin prism lens", 0, 2, {-0.12f, 0.04f, -0.01f, 0.002f, 0.001f, -0.002f, 0.003f, -0.001f}},
        {"fisheye", 1, 1, {0.02f, -0.01f, 0.001f, 0.0f}},
        {"equirectangular", 3, 0, {}},
    };
    std::mt19937_64 random(20261127);
    std::uniform_real_distribution<double> wide(-1.6, 1.6), depth(-0.2, 1.0);
    int failures = 0;
    for (const Case& c : cases) {
        camhost::Camera cam;
        cam.model = c.model; cam.tier = c.tier; cam.width = 640; cam.height = 360;
        cam.fx = c.model == 3 ? 640 / 6.283185307179586 : 420; cam.fy = c.model == 3 ? 360 / 3.141592653589793 : 415;
        cam.cx = 318.5; cam.cy = 181.25;
        std::memcpy(cam.dist, c.dist, sizeof cam.dist);
        long long kept = 0, outside = 0, mismatched = 0;
        for (int i = 0; i < 400000; i++) {
            // Mostly near the frame's cone, some behind the camera and some on the optical plane.
            const double ray[3] = {wide(random), wide(random), i % 50 ? 1.0 : depth(random)};
            double a[2] = {0, 0}, b[2] = {0, 0};
            const bool expected = by_definition(cam, ray, a), actual = camhost::ray_in_frame(cam, ray, b);
            if (expected != actual || (expected && std::memcmp(a, b, sizeof a))) mismatched++;
            (expected ? kept : outside)++;
        }
        // Every ray lands somewhere in a full panorama, so only the other models have rays outside.
        const bool ok = !mismatched && kept > 1000 && (c.model == 3 || outside > 1000);
        std::printf("%s  %s: %lld in frame, %lld not, %lld mismatched\n", ok ? "ok  " : "BAD ", c.name, kept, outside, mismatched);
        failures += !ok;
    }
    // A panorama's float intrinsics put its edges a hair past +-pi: they still have rays.
    for (const int w : {1024, 3840, 4096, 8192}) {
        const float fx = (float)(w / 6.283185307179586), fy = (float)(w / 2 / 3.141592653589793);
        const float cx = (float)(w / 2), cy = (float)(w / 4);
        int lost = 0;
        for (const double px : {0.0, 0.5 * w, (double)w})
            for (const double py : {0.0, 0.25 * w, 0.5 * w}) {
                double r[3];
                lost += !camhost::generate_ray((px - cx) / fx, (py - cy) / fy, 3, 0, nullptr, r) ||
                        std::fabs(r[0] * r[0] + r[1] * r[1] + r[2] * r[2] - 1.0) > 1e-9;
            }
        std::printf("%s  equirectangular %d wide: %d edge rays lost\n", lost ? "BAD " : "ok  ", w, lost);
        failures += lost != 0;
    }
    std::printf(failures ? "FAIL %d\n" : "PASS ray_in_frame matches ray_pixel and the frame bounds\n", failures);
    return failures ? 1 : 0;
}
