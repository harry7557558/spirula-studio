// Spherical Voronoi skybox kernels on either backend, both versions (`sv`,
// `sv_1`). `check` compares them with a dense double-precision CPU reference
// over pinhole and fisheye rays, the image gradient rebuilt from a render
// gradient, transmittance and draw mask as the engine passes it; `dump`/
// `compare` add the cross-backend check over the distortion tiers; and
// `bench` times forward and backward per resolution and cell count, next to
// the degree-4 SH skybox.
//
//   ./background_sv_parity check | bench
//   CUDA build:   ./background_sv_parity dump ref.bin
//   Vulkan build: ./background_sv_parity compare ref.bin

#include <backend/tests/DistortionFixture.h>
#include <kernels/background/BackgroundSphericalHarmonics.cuh>
#include <kernels/background/BackgroundSphericalVoronoi.cuh>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <random>
#include <string>
#include <vector>

using backend::MemcpyKind;

namespace {

template <typename T>
T* upload(const std::vector<T>& host) {
    T* d = (T*)backend::device_malloc(std::max<size_t>(host.size(), 1) * sizeof(T));
    if (!host.empty())
        backend::memcpy_sync(d, host.data(), host.size() * sizeof(T), MemcpyKind::HostToDevice);
    return d;
}

std::vector<float> download(const float* d, int64_t n) {
    std::vector<float> h((size_t)n);
    backend::memcpy_sync(h.data(), d, n * sizeof(float), MemcpyKind::DeviceToHost);
    return h;
}

TorchTensorView ttv(const void* p, std::vector<int64_t> shape) {
    return std::make_tuple((uint64_t)p, (uint32_t)4, std::move(shape));
}

struct Camera {
    std::string model;
    std::vector<float> viewmats, intrins;  // [B,16] world->camera, [B,4]
};

// Random orientations; `focal` in units of the width.
Camera make_cameras(const std::string& model, int B, int W, int H, float focal,
                    std::mt19937& rng) {
    std::uniform_real_distribution<float> yaw(-3.14159f, 3.14159f), pitch(-1.2f, 1.2f);
    Camera c;
    c.model = model;
    for (int b = 0; b < B; b++) {
        const float y = yaw(rng), x = pitch(rng);
        const float cy = std::cos(y), sy = std::sin(y), cx = std::cos(x), sx = std::sin(x);
        // R = Rx(pitch) * Ry(yaw), then a translation the skybox ignores.
        const float R[9] = {cy, 0, sy, sx * sy, cx, -sx * cy, -cx * sy, sx, cx * cy};
        const float vm[16] = {R[0], R[1], R[2], 0.3f, R[3], R[4], R[5], -0.2f,
                              R[6], R[7], R[8], 1.0f, 0, 0, 0, 1};
        c.viewmats.insert(c.viewmats.end(), vm, vm + 16);
        const float in[4] = {focal * W, focal * W, 0.5f * W + 3.0f, 0.5f * H - 2.0f};
        c.intrins.insert(c.intrins.end(), in, in + 4);
    }
    return c;
}

// A jittered seed with log sharpness log(K/8 * scale) +- spread.
std::vector<float> make_params(int K, float scale, float spread, std::mt19937& rng) {
    std::vector<float> p = sv_seed_params(K);
    std::normal_distribution<float> jitter(0.0f, 0.05f);
    std::uniform_real_distribution<float> color(-0.5f, 0.5f), sharp(-1.0f, 1.0f);
    for (int k = 0; k < K; k++) {
        for (int a = 0; a < 3; a++) p[3 * k + a] = 1.3f * (p[3 * k + a] + jitter(rng));
        p[3 * K + k] += std::log(scale) + spread * sharp(rng);
        for (int a = 0; a < 3; a++) p[4 * K + 3 * k + a] = color(rng);
    }
    return p;
}

// The undistorted world ray (pinhole or equidistant fisheye), unit length.
void cpu_ray(const Camera& c, int b, int px, int py, double d[3]) {
    const float* vm = &c.viewmats[16 * b];
    const float* in = &c.intrins[4 * b];
    const double u = (px + 0.5 - in[2]) / in[0], v = (py + 0.5 - in[3]) / in[1];
    double cam[3] = {u, v, 1.0};
    if (c.model == "FISHEYE") {
        const double r = std::sqrt(u * u + v * v);
        const double s = r < 1e-3 ? 1.0 - r * r / 6.0 : std::sin(r) / r;
        cam[0] = u * s; cam[1] = v * s; cam[2] = std::cos(r);
    }
    const double n = std::sqrt(cam[0] * cam[0] + cam[1] * cam[1] + cam[2] * cam[2]);
    for (int i = 0; i < 3; i++)
        d[i] = (vm[i] * cam[0] + vm[4 + i] * cam[1] + vm[8 + i] * cam[2]) / n;
}

struct Run {
    std::vector<float> rgb, lse, grad;
};

// The appearance chain's leftovers the backward reads its gradient from: the
// render gradient, the transmittance and (when `mask_w` > 0) a draw mask whose
// bit 1 keeps the skybox.
struct Grad {
    std::vector<float> v, T;
    std::vector<uint8_t> mask;
    int mask_h = 0, mask_w = 0;
    // dL/d skybox at flat pixel i of image b, (x, y), as SkyboxImageGrad.h.
    float at(int64_t i, int b, int x, int y, int W, int H, int ch) const {
        if (mask_w > 0) {
            const float fx = ((float)x + 0.5f) * mask_w / W - 0.5f;
            const float fy = ((float)y + 0.5f) * mask_h / H - 0.5f;
            const int mx = std::max(0, std::min(mask_w - 1, (int)std::floor(fx + 0.5f)));
            const int my = std::max(0, std::min(mask_h - 1, (int)std::floor(fy + 0.5f)));
            if (!(mask[((int64_t)b * mask_h + my) * mask_w + mx] & 2)) return 0.0f;
        }
        return T[i] * v[3 * i + ch];
    }
};

Run run_gpu(const Camera& cam, const char* dist, const float* d_dist, int B, int W, int H, int K,
            int version, const std::vector<float>& params, const Grad& grad) {
    const int64_t pix = (int64_t)B * H * W;
    float* d_vm = upload(cam.viewmats);
    float* d_in = upload(cam.intrins);
    float* d_p = upload(params);
    float* d_out = upload(std::vector<float>(pix * 3, 0.0f));
    float* d_lse = upload(std::vector<float>(pix, 0.0f));
    float* d_v = upload(grad.v);
    float* d_T = upload(grad.T);
    uint8_t* d_mask = grad.mask_w > 0 ? upload(grad.mask) : nullptr;
    float* d_g = upload(std::vector<float>(params.size(), 0.0f));
    const auto dist_tv = ttv(d_dist, {d_dist ? (int64_t)B : 0, (int64_t)kCameraDistortionParams});
    render_background_sv_forward(W, H, cam.model, dist, K, version, ttv(d_vm, {B, 4, 4}), ttv(d_in, {B, 4}),
                                 dist_tv, ttv(d_p, {(int64_t)params.size()}),
                                 ttv(d_out, {B, H, W, 3}), ttv(d_lse, {B, H, W}));
    SkyboxImageGrad g;
    g.v_render = d_v;
    g.transmittance = d_T;
    g.draw = d_mask ? 1 : 0;
    g.draw_mask = d_mask;
    g.mask_h = grad.mask_h;
    g.mask_w = grad.mask_w;
    render_background_sv_backward(W, H, cam.model, dist, K, version, ttv(d_vm, {B, 4, 4}), ttv(d_in, {B, 4}),
                                  dist_tv, ttv(d_p, {(int64_t)params.size()}),
                                  ttv(d_out, {B, H, W, 3}), ttv(d_lse, {B, H, W}), g,
                                  ttv(d_g, {(int64_t)params.size()}));
    backend::device_synchronize();
    Run r{download(d_out, pix * 3), download(d_lse, pix), download(d_g, (int64_t)params.size())};
    for (float* p : {d_vm, d_in, d_p, d_out, d_lse, d_v, d_T, d_g}) backend::device_free(p);
    if (d_mask) backend::device_free(d_mask);
    return r;
}

// With `masked`, a 7x5 draw mask per image.
Grad make_grad(int B, int W, int H, bool masked, std::mt19937& rng) {
    const int64_t pix = (int64_t)B * H * W;
    std::uniform_real_distribution<float> u(-1.0f, 1.0f), t(0.0f, 1.0f);
    Grad g;
    g.v.resize(pix * 3);
    for (auto& x : g.v) x = u(rng);
    // Every third pixel covered by splats: no gradient there.
    for (int64_t i = 0; i < pix; i += 3) g.v[3 * i] = g.v[3 * i + 1] = g.v[3 * i + 2] = 0.0f;
    g.T.resize(pix);
    for (auto& x : g.T) x = t(rng);
    if (masked) {
        g.mask_w = 7;
        g.mask_h = 5;
        g.mask.resize((size_t)B * g.mask_h * g.mask_w);
        for (auto& m : g.mask) m = (uint8_t)(rng() & 3u);
    }
    return g;
}

// Dense reference of the forward and of the gradient, in double.
bool check_one(int version, const std::string& model, int K, float scale, float spread, int W,
               int H, int B, bool masked = false) {
    std::mt19937 rng(1234u + (unsigned)K);
    const Camera cam = make_cameras(model, B, W, H, model == "FISHEYE" ? 0.35f : 0.5f, rng);
    const std::vector<float> p = make_params(K, scale, spread, rng);
    const Grad grad = make_grad(B, W, H, masked, rng);
    const Run got = run_gpu(cam, "NONE", nullptr, B, W, H, K, version, p, grad);
    const double shift = sv_logit_shift(version);

    std::vector<double> site(3 * K), tau(K), inv(K);
    for (int k = 0; k < K; k++) {
        const double s[3] = {p[3 * k], p[3 * k + 1], p[3 * k + 2]};
        const double n = std::sqrt(s[0] * s[0] + s[1] * s[1] + s[2] * s[2]);
        inv[k] = 1.0 / n;
        tau[k] = std::exp(std::min((double)p[3 * K + k], (double)SV_MAX_LOG_TAU));
        for (int a = 0; a < 3; a++) site[3 * k + a] = s[a] / n;
    }
    double err_rgb = 0, err_lse = 0, tau_max = 0, lse_max = 0;
    for (double t : tau) tau_max = std::max(tau_max, t);
    std::vector<double> g(7 * K, 0.0), w(K), l(K);
    for (int b = 0; b < B; b++)
        for (int py = 0; py < H; py++)
            for (int px = 0; px < W; px++) {
                const int64_t i = ((int64_t)b * H + py) * W + px;
                double d[3];
                cpu_ray(cam, b, px, py, d);
                double m = -1e300;
                for (int k = 0; k < K; k++) {
                    l[k] = tau[k] * (site[3 * k] * d[0] + site[3 * k + 1] * d[1] + site[3 * k + 2] * d[2] - shift);
                    m = std::max(m, l[k]);
                }
                double z = 0;
                for (int k = 0; k < K; k++) z += std::exp(l[k] - m);
                const double lse = m + std::log(z);
                double rgb[3] = {0, 0, 0};
                for (int k = 0; k < K; k++) {
                    w[k] = std::exp(l[k] - lse);
                    for (int a = 0; a < 3; a++) rgb[a] += w[k] * p[4 * K + 3 * k + a];
                }
                double gg[3], h = 0;
                for (int a = 0; a < 3; a++) {
                    const double out = std::max(rgb[a] + 0.5, 0.0);
                    err_rgb = std::max(err_rgb, std::fabs(out - got.rgb[3 * i + a]));
                    gg[a] = out > 0 ? grad.at(i, b, px, py, W, H, a) : 0.0;
                    h += gg[a] * rgb[a];
                }
                err_lse = std::max(err_lse, std::fabs(lse - got.lse[i]));
                lse_max = std::max(lse_max, std::fabs(lse));
                for (int k = 0; k < K; k++) {
                    const float* c = &p[4 * K + 3 * k];
                    const double vl = w[k] * (gg[0] * c[0] + gg[1] * c[1] + gg[2] * c[2] - h);
                    const double sd = site[3 * k] * d[0] + site[3 * k + 1] * d[1] + site[3 * k + 2] * d[2];
                    for (int a = 0; a < 3; a++) {
                        g[4 * K + 3 * k + a] += w[k] * gg[a];
                        g[3 * k + a] += vl * tau[k] * inv[k] * (d[a] - site[3 * k + a] * sd);
                    }
                    if (p[3 * K + k] < SV_MAX_LOG_TAU) g[3 * K + k] += vl * tau[k] * (sd - shift);
                }
            }
    double g_max = 0, err_g = 0;
    for (int i = 0; i < 7 * K; i++) {
        g_max = std::max(g_max, std::fabs(g[i]));
        err_g = std::max(err_g, std::fabs(g[i] - got.grad[i]));
    }
    // float logits round at ~1e-7 of tau, and `sv`'s log-sum-exp is as large as tau.
    const bool ok = err_rgb <= 1e-5 + 2e-7 * tau_max &&
                    err_lse <= 1e-5 + 4e-7 * tau_max + 1e-6 * lse_max &&
                    err_g <= (1e-4 + 1e-6 * tau_max) * std::max(1.0, g_max);
    std::printf("%s %-4s %-7s K=%-5d sharpness x%-3g +-%.1f %dx%dx%d%s: rgb %.1e  lse %.1e  grad %.1e of %.1e\n",
                ok ? "ok  " : "FAIL", sv_format_name(version), model.c_str(), K, scale, spread, W,
                H, B, masked ? " masked" : "", err_rgb, err_lse, err_g, g_max);
    return ok;
}

int check() {
    int bad = 0;
    for (int version : {0, 1}) {
        for (const char* model : {"PINHOLE", "FISHEYE"})
            for (float spread : {0.0f, 0.5f})
                for (int K : {1, 7, 64, 300, 1024})
                    for (float scale : {1.0f, 8.0f})
                        bad += !check_one(version, model, K, scale, spread, 61, 47, 2);
        bad += !check_one(version, "PINHOLE", 4096, 1.0f, 0.0f, 40, 30, 1);
        bad += !check_one(version, "FISHEYE", 64, 1.0f, 0.5f, 61, 47, 2, true);
    }
    // Past 65535 tiles either way, which Vulkan folds into a second grid axis.
    bad += !check_one(1, "PINHOLE", 2, 1.0f, 0.5f, 32, 32 * 65536 + 32, 1);
    std::printf(bad ? "background_sv_parity: %d FAILED\n" : "background_sv_parity: PASSED\n", bad);
    return bad ? 1 : 0;
}

// Every camera model and distortion tier; `out` collects what the backends
// must agree on.
void parity_runs(std::vector<float>& out) {
    constexpr int B = 2, W = 64, H = 48;
    const char* const models[] = {"PINHOLE", "FISHEYE", "EQUISOLID", "EQUIRECTANGULAR"};
    const std::vector<float> dist = dist_fixture::distortion_rows(B);
    float* d_dist = upload(dist);
    for (int version : {0, 1})
    for (int m = 0; m < 4; m++)
        for (int t = 0; t < dist_fixture::kNumTiers[m]; t++) {
            const int tier = dist_fixture::kTiers[m][t];
            std::mt19937 rng(77u + 13u * (unsigned)m + (unsigned)tier + 101u * (unsigned)version);
            const float focal = m == 0 ? 0.5f : m == 3 ? 1.0f / 6.2831853f : 0.35f;
            Camera cam = make_cameras(models[m], B, W, H, focal, rng);
            if (m == 3)  // equirectangular: uv is (lon, lat)
                for (int b = 0; b < B; b++) {
                    cam.intrins[4 * b + 1] = (float)H / 3.14159265f;
                    cam.intrins[4 * b + 2] = 0.5f * W;
                    cam.intrins[4 * b + 3] = 0.5f * H;
                }
            const int K = t == 0 ? 300 : 64;
            const std::vector<float> p = make_params(K, 1.0f, 0.5f, rng);
            const Run r = run_gpu(cam, dist_fixture::kTierNames[tier],
                                  d_dist + dist_fixture::row_offset(tier, B), B, W, H, K, version, p,
                                  make_grad(B, W, H, t == 1, rng));
            for (const auto* v : {&r.rgb, &r.lse, &r.grad}) out.insert(out.end(), v->begin(), v->end());
        }
    backend::device_free(d_dist);
}

int dump_or_compare(bool dumping, const char* path) {
    std::vector<float> got;
    parity_runs(got);
    if (dumping) {
        std::ofstream f(path, std::ios::binary);
        const int64_t n = (int64_t)got.size();
        f.write((const char*)&n, 8);
        f.write((const char*)got.data(), n * 4);
        std::printf("background_sv_parity: dumped %lld floats to %s\n", (long long)n, path);
        return f ? 0 : 1;
    }
    std::ifstream f(path, std::ios::binary);
    int64_t n = 0;
    f.read((char*)&n, 8);
    if (!f || n != (int64_t)got.size()) {
        std::fprintf(stderr, "background_sv_parity: %s holds %lld floats, this run %zu\n", path,
                     (long long)n, got.size());
        return 1;
    }
    std::vector<float> ref((size_t)n);
    f.read((char*)ref.data(), n * 4);
    // Gradients sum many atomics in a different order, and the backends round
    // exp differently.
    int64_t viol = 0;
    double max_abs = 0;
    for (int64_t i = 0; i < n; i++) {
        const double d = std::fabs((double)got[i] - (double)ref[i]);
        max_abs = std::max(max_abs, d);
        if (!(d <= 2e-3 + 2e-4 * std::fabs((double)ref[i]))) viol++;
    }
    const bool pass = viol <= n / 1000;
    std::printf("background_sv_parity: %lld floats, max_abs %.3g, violations %lld: %s\n",
                (long long)n, max_abs, (long long)viol, pass ? "PASSED" : "FAILED");
    return pass ? 0 : 1;
}

template <class F>
double time_ms(F&& f) {
    for (int i = 0; i < 3; i++) f();
    backend::device_synchronize();
    const auto t0 = std::chrono::steady_clock::now();
    constexpr int kRuns = 20;
    for (int i = 0; i < kRuns; i++) f();
    backend::device_synchronize();
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() /
           kRuns;
}

int bench() {
    std::mt19937 rng(99u);
    std::printf("%-11s %-24s %9s %9s\n", "resolution", "skybox", "fwd ms", "bwd ms");
    for (const auto& size :
         {std::pair<int, int>{1280, 720}, {1920, 1080}, {3840, 2160}, {6336, 9504}}) {
        const int W = size.first, H = size.second;  // C++17 lambdas can't capture structured bindings
        const Camera cam = make_cameras("PINHOLE", 1, W, H, 0.5f, rng);
        const int64_t pix = (int64_t)H * W;
        float* d_vm = upload(cam.viewmats);
        float* d_in = upload(cam.intrins);
        float* d_out = upload(std::vector<float>(pix * 3, 0.0f));
        float* d_lse = upload(std::vector<float>(pix, 0.0f));
        std::vector<float> v(pix * 3);
        std::uniform_real_distribution<float> u(-1.0f, 1.0f);
        for (auto& x : v) x = u(rng);
        float* d_v = upload(v);
        float* d_T = upload(std::vector<float>(pix, 1.0f));
        SkyboxImageGrad grad;
        grad.v_render = d_v;
        grad.transmittance = d_T;
        const auto none = ttv(nullptr, {0, (int64_t)kCameraDistortionParams});
        char res[32];
        std::snprintf(res, sizeof res, "%dx%d", W, H);
        {
            std::vector<float> sh(25 * 3);
            for (auto& x : sh) x = 0.3f * u(rng);
            float* d_sh = upload(sh);
            float* d_vsh = upload(std::vector<float>(75, 0.0f));
            const double f = time_ms([&] {
                render_background_sh_forward(W, H, "PINHOLE", "NONE", 4, ttv(d_vm, {1, 4, 4}),
                                             ttv(d_in, {1, 4}), none, ttv(d_sh, {25, 3}),
                                             ttv(d_out, {1, H, W, 3}));
            });
            const double b = time_ms([&] {
                render_background_sh_backward(W, H, "PINHOLE", "NONE", 4, ttv(d_vm, {1, 4, 4}),
                                              ttv(d_in, {1, 4}), none, ttv(d_out, {1, H, W, 3}),
                                              grad, ttv(d_vsh, {25, 3}));
            });
            std::printf("%-11s %-24s %9.3f %9.3f\n", res, "SH degree 4", f, b);
            backend::device_free(d_sh);
            backend::device_free(d_vsh);
        }
        // Uniform sharpness is the seed; a spread one is what training moves
        // towards, which prunes cells for `sv` and not for `sv_1`.
        for (int version : {0, 1})
        for (float spread : {0.0f, 0.5f})
            for (int K : {16, 64, 256, 1024, 4096}) {
                const std::vector<float> p = make_params(K, 1.0f, spread, rng);
                float* d_p = upload(p);
                float* d_g = upload(std::vector<float>(p.size(), 0.0f));
                const auto params = ttv(d_p, {(int64_t)p.size()});
                const double f = time_ms([&] {
                    render_background_sv_forward(W, H, "PINHOLE", "NONE", K, version, ttv(d_vm, {1, 4, 4}),
                                                 ttv(d_in, {1, 4}), none, params,
                                                 ttv(d_out, {1, H, W, 3}), ttv(d_lse, {1, H, W}));
                });
                const double b = time_ms([&] {
                    render_background_sv_backward(W, H, "PINHOLE", "NONE", K, version, ttv(d_vm, {1, 4, 4}),
                                                  ttv(d_in, {1, 4}), none, params,
                                                  ttv(d_out, {1, H, W, 3}), ttv(d_lse, {1, H, W}),
                                                  grad, ttv(d_g, {(int64_t)p.size()}));
                });
                char name[48];
                std::snprintf(name, sizeof name, "%s %d cells%s", sv_format_name(version), K,
                              spread > 0 ? ", spread" : "");
                std::printf("%-11s %-24s %9.3f %9.3f\n", res, name, f, b);
                backend::device_free(d_p);
                backend::device_free(d_g);
            }
        for (float* p : {d_vm, d_in, d_out, d_lse, d_v, d_T}) backend::device_free(p);
    }
    return 0;
}

}  // namespace

int main(int argc, char** argv) {
    const std::string mode = argc > 1 ? argv[1] : "";
    if (mode == "check" && argc == 2) return check();
    if (mode == "bench" && argc == 2) return bench();
    if ((mode == "dump" || mode == "compare") && argc == 3) {
        const int bad = check();
        return dump_or_compare(mode == "dump", argv[2]) | bad;
    }
    std::fprintf(stderr, "usage: %s check | bench | dump <ref.bin> | compare <ref.bin>\n", argv[0]);
    return 2;
}
