// A first render that sees no splat, and its backward, must come back empty,
// not throw: its zero-size screen rows have no buffer yet (issue #504), which
// the exact footprints of 3DGUT and 2DGS must not mistake for missing rows.
//
//   ./empty_view_render

#include <engine/Engine.h>
#include <engine/EngineState.h>

#include <algorithm>
#include <cstdio>
#include <exception>
#include <string>
#include <vector>

static constexpr int64_t N = 64;
static constexpr int W = 96, H = 64;
static constexpr int NUM_SH = 15;

static TorchTensorView ttv(const void* p, std::vector<int64_t> shape) {
    return std::make_tuple((uint64_t)p, (uint32_t)4, std::move(shape));
}

int main() {
    // A cluster straight behind the camera, which looks down +z.
    std::vector<float> means(N * 3), quats(N * 4, 0.0f), scales(N * 3, -3.0f),
        opac(N, 2.0f), dc(N * 3, 0.5f), sh(N * NUM_SH * 3, 0.0f);
    for (int64_t i = 0; i < N; i++) {
        means[3 * i + 0] = 0.01f * (float)(i % 8);
        means[3 * i + 1] = 0.01f * (float)(i / 8);
        means[3 * i + 2] = -3.0f;
        quats[4 * i] = 1.0f;
    }

    std::vector<float> vm = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    std::vector<float> intr = {60.0f, 60.0f, W / 2.0f, H / 2.0f};
    std::vector<float> dist(kCameraDistortionParams, 0.0f);

    int failures = 0;
    // An ellipse-footprint lens and one binned on tile rays.
    for (const char* distortion : {"NONE", "OPENCV"})
        for (const char* prim : {"3dgut", "2dgs", "3dgs", "mip"})
            for (bool packed : {true, false}) {
                // Each case a first render: the reset frees every pool slot.
                engine_reset();
                set_data_3dgs(N, ttv(means.data(), {N, 3}), ttv(quats.data(), {N, 4}),
                              ttv(scales.data(), {N, 3}), ttv(opac.data(), {N, 1}),
                              ttv(dc.data(), {N, 3}), ttv(sh.data(), {N, NUM_SH, 3}), 0);
                set_camera_params(W, H, "PINHOLE", distortion, ttv(vm.data(), {1, 4, 4}),
                                  ttv(intr.data(), {1, 4}),
                                  ttv(dist.data(), {1, kCameraDistortionParams}));
                std::string err;
                try {
                    forward_3dgs(prim, 3, packed);
                    backend::device_synchronize();
                    if (const char* e = backend::last_error()) err = e;
                } catch (const std::exception& e) {
                    err = e.what();
                }
                float max_alpha = 0.0f;
                if (err.empty()) {
                    std::vector<float> rgb(H * W * 3), depth(H * W), Ts(H * W),
                        raw(H * W * 3);
                    engine_copy_render_to_host(
                        ttv(rgb.data(), {1, H, W, 3}), ttv(depth.data(), {1, H, W, 1}),
                        ttv(Ts.data(), {1, H, W, 1}), ttv(raw.data(), {1, H, W, 3}),
                        std::make_tuple((uint64_t)0, 4u, std::vector<int64_t>{0}));
                    for (float t : Ts) max_alpha = std::max(max_alpha, 1.0f - t);
                    try {
                        std::vector<float> v_rgb(H * W * 3, 1.0f), v_zero(H * W, 0.0f);
                        engine_backward_from_render_grad(ttv(v_rgb.data(), {1, H, W, 3}),
                                                         ttv(v_zero.data(), {1, H, W, 1}),
                                                         ttv(v_zero.data(), {1, H, W, 1}));
                        backend::device_synchronize();
                        if (const char* e = backend::last_error()) err = e;
                    } catch (const std::exception& e) {
                        err = std::string("backward: ") + e.what();
                    }
                }
                const bool ok = err.empty() && max_alpha < 1e-6f;
                std::printf("%-6s %-5s %-6s: %s%s\n", distortion, prim, packed ? "packed" : "dense",
                            ok ? "ok" : "FAILED ", err.c_str());
                failures += ok ? 0 : 1;
            }
    std::printf(failures ? "empty_view_render: FAILED\n" : "empty_view_render: PASSED\n");
    return failures ? 1 : 0;
}
