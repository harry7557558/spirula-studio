// An equirect render turned half a turn about its vertical is the same picture
// rolled by half its width. Splats in a shell round the camera cross the seam,
// so the edge columns hold only if each primitive draws across it. The summed
// image is then the same function of the splats from either camera, so each
// splat's gradient must match too (direct panorama training runs the backward).
//
//   ./equirect_seam

#include <engine/Engine.h>
#include <engine/EngineState.h>

#include <cmath>
#include <cstdio>
#include <random>
#include <vector>

static constexpr int64_t N = 3000;
static constexpr int C = 2;
static constexpr int W = 256, H = 128;
static constexpr int NUM_SH = 15;

static TorchTensorView ttv(const void* p, std::vector<int64_t> shape) {
    return std::make_tuple((uint64_t)p, (uint32_t)4, std::move(shape));
}

int main() {
    std::mt19937 rng(20261211u);
    auto uf = [&](float lo, float hi) {
        return lo + (hi - lo) * (float)(rng() & 0xffffff) / 16777215.0f;
    };

    std::vector<float> means(N * 3), quats(N * 4), scales(N * 3), opac(N), dc(N * 3),
        sh(N * NUM_SH * 3, 0.0f);
    for (int64_t i = 0; i < N; i++) {
        float d[3], n2;
        do {
            for (float& c : d) c = uf(-1.f, 1.f);
            n2 = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
        } while (n2 < 1e-4f || n2 > 1.f);
        const float r = uf(1.5f, 4.f) / std::sqrt(n2);
        for (int k = 0; k < 3; k++) means[3 * i + k] = d[k] * r;
        for (int k = 0; k < 4; k++) quats[4 * i + k] = uf(-1.f, 1.f);
        quats[4 * i] += 2.f;  // never near zero
        for (int k = 0; k < 3; k++) scales[3 * i + k] = uf(-3.5f, -1.5f);
        opac[i] = uf(-1.f, 3.f);
        for (int k = 0; k < 3; k++) dc[3 * i + k] = uf(-0.5f, 1.5f);
    }
    set_data_3dgs(N, ttv(means.data(), {N, 3}), ttv(quats.data(), {N, 4}),
                  ttv(scales.data(), {N, 3}), ttv(opac.data(), {N, 1}),
                  ttv(dc.data(), {N, 3}), ttv(sh.data(), {N, NUM_SH, 3}), 0);

    // World to camera: the identity, then half a turn about y (lon + pi).
    std::vector<float> vm = {
        1, 0, 0, 0,   0, 1, 0, 0,   0, 0, 1, 0,   0, 0, 0, 1,
        -1, 0, 0, 0,  0, 1, 0, 0,   0, 0, -1, 0,  0, 0, 0, 1,
    };
    const float f = W / (2.0f * 3.14159265358979f);
    std::vector<float> intr = {f, f, W / 2.0f, H / 2.0f, f, f, W / 2.0f, H / 2.0f};
    std::vector<float> dist(C * kCameraDistortionParams, 0.0f);
    auto set_cameras = [&](int first, int count) {
        set_camera_params(W, H, "EQUIRECTANGULAR", "NONE",
                          ttv(vm.data() + 16 * first, {count, 4, 4}),
                          ttv(intr.data() + 4 * first, {count, 4}),
                          ttv(dist.data() + kCameraDistortionParams * first,
                              {count, kCameraDistortionParams}));
    };

    int failures = 0;
    for (const char* prim : {"3dgs", "mip", "3dgut", "2dgs"}) {
        set_cameras(0, C);
        forward_3dgs(prim, 3, false);
        backend::device_synchronize();
        if (const char* err = backend::last_error()) {
            std::fprintf(stderr, "backend error (%s): %s\n", prim, err);
            return 1;
        }
        std::vector<float> rgb(C * H * W * 3), depth(C * H * W), Ts(C * H * W),
            raw(C * H * W * 3);
        engine_copy_render_to_host(ttv(rgb.data(), {C, H, W, 3}), ttv(depth.data(), {C, H, W, 1}),
                                   ttv(Ts.data(), {C, H, W, 1}), ttv(raw.data(), {C, H, W, 3}),
                                   std::make_tuple((uint64_t)0, 4u, std::vector<int64_t>{0}));
        // Columns from the seam: 0-3 at it, then the rest of the frame.
        double edge = 0, rest = 0, edge_max = 0;
        int n_edge = 0, n_rest = 0;
        for (int y = 0; y < H; y++)
            for (int x = 0; x < W; x++)
                for (int c = 0; c < 3; c++) {
                    const float a = rgb[((size_t)y * W + x) * 3 + c];
                    const float b = rgb[((size_t)(H + y) * W + (x + W / 2) % W) * 3 + c];
                    const double e = std::fabs(a - b);
                    if (std::min(x, W - 1 - x) < 4) {
                        edge += e, ++n_edge;
                        edge_max = std::max(edge_max, e);
                    } else {
                        rest += e, ++n_rest;
                    }
                }
        edge /= n_edge;
        rest /= n_rest;
        // Float rounding and near-tie sort flips allow a little; a cut seam
        // leaves splats half drawn, far above it.
        const bool ok = edge < 2e-3 && edge_max < 0.1 && rest < 2e-3;
        std::printf("%-5s: seam columns mean %.2e max %.2e, rest mean %.2e  %s\n", prim, edge,
                    edge_max, rest, ok ? "ok" : "FAILED");
        failures += ok ? 0 : 1;

        // d(sum of the image)/d(splat) from each camera alone.
        const int64_t M = engine_get_max_num_splats();
        std::vector<float> grad[2];
        for (int c = 0; c < C; c++) {
            set_cameras(c, 1);
            forward_3dgs(prim, 3, false);
            std::vector<float> v_rgb(H * W * 3, 1.0f), v_zero(H * W, 0.0f);
            engine_backward_from_render_grad(ttv(v_rgb.data(), {1, H, W, 3}),
                                             ttv(v_zero.data(), {1, H, W, 1}),
                                             ttv(v_zero.data(), {1, H, W, 1}));
            backend::device_synchronize();
            std::vector<float> gm(M * 3), gq(M * 4), gs(M * 3), go(M), gd(M * 3),
                gsh(M * engine_get_num_sh() * 3);
            engine_copy_grads_to_host(ttv(gm.data(), {M, 3}), ttv(gq.data(), {M, 4}),
                                      ttv(gs.data(), {M, 3}), ttv(go.data(), {M, 1}),
                                      ttv(gd.data(), {M, 3}), ttv(gsh.data(), {M, engine_get_num_sh(), 3}));
            for (const auto* g : {&gm, &gq, &gs, &go, &gd})
                grad[c].insert(grad[c].end(), g->begin(), g->begin() + N * (g->size() / M));
        }
        double num = 0, den = 0, worst = 0, scale = 0;
        for (size_t i = 0; i < grad[0].size(); i++) {
            const double d = grad[0][i] - grad[1][i];
            num += d * d, den += (double)grad[0][i] * grad[0][i];
            worst = std::max(worst, std::fabs(d));
            scale = std::max(scale, (double)std::fabs(grad[0][i]));
        }
        const double rel = std::sqrt(num / std::max(den, 1e-30)), rel_max = worst / scale;
        const bool gok = rel < 1e-3 && rel_max < 1e-2;
        std::printf("%-5s: gradients rel %.2e, max %.2e of the largest  %s\n", prim, rel,
                    rel_max, gok ? "ok" : "FAILED");
        failures += gok ? 0 : 1;
    }
    std::printf(failures ? "equirect_seam: FAILED\n" : "equirect_seam: PASSED\n");
    return failures ? 1 : 0;
}
