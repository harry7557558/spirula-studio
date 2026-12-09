// A viewer's equirectangular background picture on either backend. `check`
// compares it with a double-precision CPU reference over pinhole and fisheye
// rays, a turned frame and odd picture sizes; `dump`/`compare` add the
// cross-backend check over every camera model and distortion tier.
//
//   ./background_image_parity check
//   CUDA build:   ./background_image_parity dump ref.bin
//   Vulkan build: ./background_image_parity compare ref.bin

#include <backend/tests/DistortionFixture.h>
#include <kernels/background/BackgroundImage.cuh>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <random>
#include <string>
#include <vector>

using backend::MemcpyKind;

namespace {

constexpr double kPi = 3.14159265358979323846;

template <typename T>
T* upload(const std::vector<T>& host) {
    T* d = (T*)backend::device_malloc(std::max<size_t>(host.size(), 1) * sizeof(T));
    if (!host.empty())
        backend::memcpy_sync(d, host.data(), host.size() * sizeof(T), MemcpyKind::HostToDevice);
    return d;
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
        const float R[9] = {cy, 0, sy, sx * sy, cx, -sx * cy, -cx * sy, sx, cx * cy};
        const float vm[16] = {R[0], R[1], R[2], 0.3f, R[3], R[4], R[5], -0.2f,
                              R[6], R[7], R[8], 1.0f, 0, 0, 0, 1};
        c.viewmats.insert(c.viewmats.end(), vm, vm + 16);
        const float in[4] = {focal * W, focal * W, 0.5f * W + 3.0f, 0.5f * H - 2.0f};
        c.intrins.insert(c.intrins.end(), in, in + 4);
    }
    return c;
}

// A rotation about a random axis.
BackgroundImageFrame make_frame(std::mt19937& rng) {
    std::normal_distribution<double> n(0.0, 1.0);
    std::uniform_real_distribution<double> ang(-3.14159, 3.14159);
    double a[3] = {n(rng), n(rng), n(rng)};
    const double len = std::sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
    for (double& v : a) v /= len;
    const double t = ang(rng), c = std::cos(t), s = std::sin(t), k = 1.0 - c;
    const double R[9] = {c + a[0] * a[0] * k,        a[0] * a[1] * k - a[2] * s, a[0] * a[2] * k + a[1] * s,
                         a[1] * a[0] * k + a[2] * s, c + a[1] * a[1] * k,        a[1] * a[2] * k - a[0] * s,
                         a[2] * a[0] * k - a[1] * s, a[2] * a[1] * k + a[0] * s, c + a[2] * a[2] * k};
    BackgroundImageFrame f;
    for (int i = 0; i < 9; i++) f.rot[i] = (float)R[i];
    return f;
}

struct Picture {
    int w = 0, h = 0;
    std::vector<uint32_t> rgba;
    std::vector<float> lut;
};

Picture make_picture(int w, int h, std::mt19937& rng) {
    Picture p;
    p.w = w;
    p.h = h;
    p.rgba.resize((size_t)w * h);
    for (auto& t : p.rgba) t = rng();
    std::uniform_real_distribution<float> u(-0.2f, 3.0f);
    p.lut.resize(256);
    for (auto& v : p.lut) v = u(rng);
    return p;
}

std::vector<float> run_gpu(const Camera& cam, const char* dist, const float* d_dist, int B,
                           int W, int H, const Picture& pic, const BackgroundImageFrame& frame) {
    const int64_t pix = (int64_t)B * H * W;
    float* d_vm = upload(cam.viewmats);
    float* d_in = upload(cam.intrins);
    uint32_t* d_img = upload(pic.rgba);
    float* d_lut = upload(pic.lut);
    float* d_out = upload(std::vector<float>(pix * 3, -1.0f));
    const auto dist_tv = ttv(d_dist, {d_dist ? (int64_t)B : 0, (int64_t)kCameraDistortionParams});
    render_background_image_forward(W, H, cam.model, dist, pic.w, pic.h, ttv(d_vm, {B, 4, 4}),
                                    ttv(d_in, {B, 4}), dist_tv,
                                    ttv(d_img, {(int64_t)pic.rgba.size()}), ttv(d_lut, {256}),
                                    frame, ttv(d_out, {B, H, W, 3}));
    backend::device_synchronize();
    std::vector<float> out((size_t)pix * 3);
    backend::memcpy_sync(out.data(), d_out, out.size() * sizeof(float), MemcpyKind::DeviceToHost);
    backend::device_free(d_vm);
    backend::device_free(d_in);
    backend::device_free(d_img);
    backend::device_free(d_lut);
    backend::device_free(d_out);
    return out;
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
    for (int i = 0; i < 3; i++) d[i] = vm[i] * cam[0] + vm[4 + i] * cam[1] + vm[8 + i] * cam[2];
}

double cpu_texel(const Picture& p, int x, int y, int ch) {
    x %= p.w;
    if (x < 0) x += p.w;
    y = std::clamp(y, 0, p.h - 1);
    return p.lut[(p.rgba[(size_t)y * p.w + x] >> (8 * ch)) & 255u];
}

bool check_one(const std::string& model, int W, int H, int B, int iw, int ih, bool turned) {
    std::mt19937 rng(4321u + (unsigned)(iw * 7 + ih));
    const Camera cam = make_cameras(model, B, W, H, model == "FISHEYE" ? 0.35f : 0.5f, rng);
    const Picture pic = make_picture(iw, ih, rng);
    const BackgroundImageFrame frame = turned ? make_frame(rng) : BackgroundImageFrame{};
    const std::vector<float> got = run_gpu(cam, "NONE", nullptr, B, W, H, pic, frame);
    double max_err = 0.0;
    int64_t viol = 0;
    const int64_t n = (int64_t)B * H * W;
    for (int b = 0; b < B; b++)
        for (int py = 0; py < H; py++)
            for (int px = 0; px < W; px++) {
                double d[3], q[3];
                cpu_ray(cam, b, px, py, d);
                for (int r = 0; r < 3; r++)
                    q[r] = frame.rot[3 * r] * d[0] + frame.rot[3 * r + 1] * d[1] +
                           frame.rot[3 * r + 2] * d[2];
                const double len = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2]);
                const double lat = std::asin(std::clamp(q[2] / len, -1.0, 1.0));
                const double lon = std::atan2(-q[1], q[0]);
                const double fx = (lon / (2.0 * kPi) + 0.5) * iw - 0.5;
                const double fy = (0.5 - lat / kPi) * ih - 0.5;
                const int x0 = (int)std::floor(fx), y0 = (int)std::floor(fy);
                const double ax = fx - x0, ay = fy - y0;
                const int64_t i = ((int64_t)b * H + py) * W + px;
                for (int ch = 0; ch < 3; ch++) {
                    const double top = cpu_texel(pic, x0, y0, ch) * (1 - ax) +
                                       cpu_texel(pic, x0 + 1, y0, ch) * ax;
                    const double bot = cpu_texel(pic, x0, y0 + 1, ch) * (1 - ax) +
                                       cpu_texel(pic, x0 + 1, y0 + 1, ch) * ax;
                    const double e = std::fabs(top * (1 - ay) + bot * ay - got[3 * i + ch]);
                    max_err = std::max(max_err, e);
                    viol += e > 1e-3;
                }
            }
    // float rays round near a texel edge, where a step of the bilinear weight
    // is a step of the texel difference times ~1e-6 of the picture's size.
    const bool ok = viol <= n * 3 / 1000 && max_err < 0.05;
    std::printf("%s %-7s %dx%dx%d picture %dx%d%s: max %.1e, %lld over 1e-3\n",
                ok ? "ok  " : "FAIL", model.c_str(), W, H, B, iw, ih, turned ? " turned" : "",
                max_err, (long long)viol);
    return ok;
}

int check() {
    int bad = 0;
    for (const char* model : {"PINHOLE", "FISHEYE"})
        for (bool turned : {false, true}) {
            bad += !check_one(model, 61, 47, 2, 64, 32, turned);
            bad += !check_one(model, 61, 47, 2, 7, 3, turned);
            bad += !check_one(model, 130, 70, 1, 1024, 512, turned);
        }
    std::printf(bad ? "background_image_parity: %d FAILED\n" : "background_image_parity: PASSED\n",
                bad);
    return bad ? 1 : 0;
}

// Every camera model and distortion tier; `out` collects what the backends
// must agree on.
void parity_runs(std::vector<float>& out) {
    constexpr int B = 2, W = 64, H = 48;
    const char* const models[] = {"PINHOLE", "FISHEYE", "EQUISOLID", "EQUIRECTANGULAR"};
    const std::vector<float> dist = dist_fixture::distortion_rows(B);
    float* d_dist = upload(dist);
    for (int m = 0; m < 4; m++)
        for (int t = 0; t < dist_fixture::kNumTiers[m]; t++) {
            const int tier = dist_fixture::kTiers[m][t];
            std::mt19937 rng(91u + 13u * (unsigned)m + (unsigned)tier);
            const float focal = m == 0 ? 0.5f : m == 3 ? 1.0f / 6.2831853f : 0.35f;
            Camera cam = make_cameras(models[m], B, W, H, focal, rng);
            if (m == 3)  // equirectangular: uv is (lon, lat)
                for (int b = 0; b < B; b++) {
                    cam.intrins[4 * b + 1] = (float)H / 3.14159265f;
                    cam.intrins[4 * b + 2] = 0.5f * W;
                    cam.intrins[4 * b + 3] = 0.5f * H;
                }
            const Picture pic = make_picture(96, 48, rng);
            const std::vector<float> r =
                run_gpu(cam, dist_fixture::kTierNames[tier],
                        d_dist + dist_fixture::row_offset(tier, B), B, W, H, pic, make_frame(rng));
            out.insert(out.end(), r.begin(), r.end());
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
        std::printf("background_image_parity: dumped %lld floats to %s\n", (long long)n, path);
        return f ? 0 : 1;
    }
    std::ifstream f(path, std::ios::binary);
    int64_t n = 0;
    f.read((char*)&n, 8);
    if (!f || n != (int64_t)got.size()) {
        std::fprintf(stderr, "background_image_parity: %s holds %lld floats, this run %zu\n", path,
                     (long long)n, got.size());
        return 1;
    }
    std::vector<float> ref((size_t)n);
    f.read((char*)ref.data(), n * 4);
    // The backends round atan2/asin differently; a texel edge turns that into
    // a small step.
    int64_t viol = 0;
    double max_abs = 0;
    for (int64_t i = 0; i < n; i++) {
        const double d = std::fabs((double)got[i] - (double)ref[i]);
        max_abs = std::max(max_abs, d);
        if (!(d <= 1e-3)) viol++;
    }
    const bool pass = viol <= n / 1000;
    std::printf("background_image_parity: %lld floats, max_abs %.3g, violations %lld: %s\n",
                (long long)n, max_abs, (long long)viol, pass ? "PASSED" : "FAILED");
    return pass ? 0 : 1;
}

}  // namespace

int main(int argc, char** argv) {
    const std::string mode = argc > 1 ? argv[1] : "";
    if (mode == "check" && argc == 2) return check();
    if ((mode == "dump" || mode == "compare") && argc == 3) {
        const int bad = check();
        return dump_or_compare(mode == "dump", argv[2]) | bad;
    }
    std::fprintf(stderr, "usage: %s check | dump <ref.bin> | compare <ref.bin>\n", argv[0]);
    return 2;
}
