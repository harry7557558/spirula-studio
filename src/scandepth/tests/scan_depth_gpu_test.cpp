// scan_depth_gpu -- a scan's maps drawn on the device against the host ones
// (app/ScanDepth.h). The device works in single precision, so a point on the
// edge between two pixels may fall either side: a small share of pixels may
// differ, and the rest agree to a millimetre and a degree.
//
//   ./build_vulkan/scan_depth_gpu_test     # a synthetic room, or SKIP

#include "app/ScanDepth.h"
#include "core/CameraModel.h"
#include "nn/Device.h"
#include "nn/vk/Context.h"
#include "nn/vk/Stream.h"
#include "scandepth/ScanDepthGpu.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <random>
#include <string>
#include <thread>
#include <vector>

namespace {

int g_failures = 0;

void expect(bool ok, const std::string& what) {
    std::printf("%s  %s\n", ok ? "ok  " : "BAD ", what.c_str());
    if (!ok) g_failures++;
}

// A 12 x 9 x 3 m room far from the origin with a ball in it, one wall sparse
// enough to need the footprints and the filters.
app::ScanCloud room() {
    const double o[3] = {500000.0, 4000000.0, 30.0};
    std::mt19937 rng(7);
    std::uniform_real_distribution<double> u(0.0, 1.0);
    std::normal_distribution<double> noise(0.0, 0.002);
    std::vector<double> xyz;
    const auto add = [&](double x, double y, double z) {
        xyz.insert(xyz.end(), {o[0] + x + noise(rng), o[1] + y + noise(rng), o[2] + z + noise(rng)});
    };
    for (int i = 0; i < 300000; i++) add(12 * u(rng) - 6, 9 * u(rng) - 4.5, i % 2 ? -1.5 : 1.5);
    for (int i = 0; i < 100000; i++) add(i % 2 ? 6 : -6, 9 * u(rng) - 4.5, 3 * u(rng) - 1.5);
    for (int i = 0; i < 60000; i++) add(12 * u(rng) - 6, 4.5, 3 * u(rng) - 1.5);
    for (int i = 0; i < 4000; i++) add(12 * u(rng) - 6, -4.5, 3 * u(rng) - 1.5);
    for (int i = 0; i < 40000; i++) {
        const double z = 2 * u(rng) - 1, a = 6.283185307 * u(rng), r = std::sqrt(1 - z * z);
        add(2 + 0.5 * r * std::cos(a), 1 + 0.5 * r * std::sin(a), 0.5 * z);
    }
    return app::build_scan_cloud(xyz, std::vector<uint8_t>(xyz.size(), 128), 2.0);
}

struct Case {
    const char* name;
    CameraModelType model;
    CameraDistortionType tier;
    int w, h;
    double f;
    std::vector<float> dist;
    bool ray;
};

app::MapCamera camera(const Case& c, double yaw) {
    app::MapCamera m;
    m.model = (int)c.model;
    m.tier = (int)c.tier;
    for (size_t k = 0; k < c.dist.size(); k++) m.dist[k] = c.dist[k];
    m.width = c.w;
    m.height = c.h;
    m.fx = m.fy = c.f;
    m.cx = c.w / 2.0;
    m.cy = c.h / 2.0;
    // Looks along (cos yaw, sin yaw, 0) with the camera's y down.
    const double s = std::sin(yaw), k = std::cos(yaw);
    const double c2w[12] = {s, 0, k, 500000.3, -k, 0, s, 4000000.0 - 0.4, 0, -1, 0, 30.1};
    std::copy(c2w, c2w + 12, m.c2w);
    return m;
}

struct Diff {
    double one = 0, depth = 0, normal = 0;   // shares: drawn by one alone, > 1 mm, > 1 degree
    size_t drawn = 0, facing = 0;
};

Diff difference(const std::vector<float>& da, const std::vector<uint8_t>& na,
                const std::vector<float>& db, const std::vector<uint8_t>& nb) {
    Diff d;
    size_t one = 0, off = 0, turned = 0;
    for (size_t k = 0; k < da.size(); k++) {
        const bool a = da[k] > 0, b = db[k] > 0;
        d.drawn += a;
        one += a != b;
        off += a && b && std::fabs(da[k] - db[k]) > 1e-3f;
        const uint8_t *p = &na[k * 3], *q = &nb[k * 3];
        const bool f = p[0] || p[1] || p[2], g = q[0] || q[1] || q[2];
        d.facing += f;
        if (!f || !g) { turned += f != g; continue; }
        double dot = 0, pp = 0, qq = 0;
        for (int c = 0; c < 3; c++) {
            const double x = p[c] / 127.5 - 1, y = q[c] / 127.5 - 1;
            dot += x * y;
            pp += x * x;
            qq += y * y;
        }
        turned += dot < 0.99985 * std::sqrt(pp * qq);
    }
    const double n = (double)std::max<size_t>(1, d.drawn);
    d.one = one / n;
    d.depth = off / n;
    d.normal = turned / (double)std::max<size_t>(1, d.facing);
    return d;
}

// Holds the stream back for `seconds`, past what SS_GPU_STALL_SECONDS below lets a wait take.
class Gate {
public:
    explicit Gate(int seconds) {
        VkSemaphoreTypeCreateInfo type{VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO};
        type.semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE;
        VkSemaphoreCreateInfo info{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        info.pNext = &type;
        const VkDevice dev = nn::vk::Context::get().device();
        expect(vkCreateSemaphore(dev, &info, nullptr, &_sem) == VK_SUCCESS, "a semaphore to wait on");
        nn::vk::Stream::get().waitOn(_sem, 1);
        _opener = std::thread([this, dev, seconds] {
            std::this_thread::sleep_for(std::chrono::seconds(seconds));
            VkSemaphoreSignalInfo open{VK_STRUCTURE_TYPE_SEMAPHORE_SIGNAL_INFO};
            open.semaphore = _sem;
            open.value = 1;
            vkSignalSemaphore(dev, &open);
        });
    }
    ~Gate() {
        _opener.join();
        const VkDevice dev = nn::vk::Context::get().device();
        vkDeviceWaitIdle(dev);
        vkDestroySemaphore(dev, _sem, nullptr);
    }

private:
    VkSemaphore _sem = VK_NULL_HANDLE;
    std::thread _opener;
};

}  // namespace

int main() {
#ifdef _WIN32
    _putenv_s("SS_GPU_STALL_SECONDS", "0.5");
#else
    setenv("SS_GPU_STALL_SECONDS", "0.5", 1);
#endif
    const app::ScanCloud cloud = room();
    auto gpu = std::make_unique<app::MapRenderer>(cloud, 1024 * 1024);
    if (gpu->device().empty()) {
        std::printf("SKIP  no device: %s\n", gpu->why_host().c_str());
        return 0;
    }
    std::printf("%s, %zu points\n", gpu->device().c_str(), cloud.size());
    const std::vector<Case> cases = {
        {"pinhole", CameraModelType::PINHOLE, CameraDistortionType::None, 800, 600, 500, {}, false},
        {"pinhole, along the ray", CameraModelType::PINHOLE, CameraDistortionType::None, 801, 599, 500, {}, true},
        {"pinhole, OpenCV lens", CameraModelType::PINHOLE, CameraDistortionType::OpenCV, 800, 600, 500,
         {-0.12f, 0.02f, 0.001f, -0.0007f}, false},
        {"fisheye", CameraModelType::FISHEYE, CameraDistortionType::None, 900, 900, 290, {}, true},
        {"fisheye, planar depth", CameraModelType::FISHEYE, CameraDistortionType::None, 900, 900, 290, {}, false},
        {"fisheye, thin prism lens", CameraModelType::FISHEYE, CameraDistortionType::ThinPrism, 900, 700, 300,
         {0.03f, -0.008f, 0.001f, -0.0002f, 0.0003f, -0.0002f, 0.0001f, 0.0001f}, true},
        {"equisolid", CameraModelType::EQUISOLID, CameraDistortionType::None, 900, 900, 320, {}, true},
        // Not a power of two, at which a wrong wrap at the seam comes out right.
        {"panorama", CameraModelType::EQUIRECTANGULAR, CameraDistortionType::None, 1000, 500, 1000 / 6.283185307, {}, true},
    };
    std::vector<std::vector<float>> depths(cases.size());
    std::vector<std::vector<uint8_t>> normals(cases.size());
    for (size_t k = 0; k < cases.size(); k++) {
        const app::MapCamera m = camera(cases[k], 0.7 + (double)k);
        std::vector<float> hd, hn;
        app::render_depth_normal(cloud, m, cases[k].ray, hd, hn);
        std::vector<uint8_t> hp(hn.size(), 0);
        for (size_t j = 0; j < hn.size(); j += 3)
            if (hn[j] != 0 || hn[j + 1] != 0 || hn[j + 2] != 0)
                for (size_t c = j; c < j + 3; c++) hp[c] = (uint8_t)(127.5f + 127.5f * hn[c] + 0.5f);
        gpu->render(m, cases[k].ray, depths[k], normals[k]);
        const Diff d = difference(hd, hp, depths[k], normals[k]);
        char b[200];
        std::snprintf(b, sizeof b, "%s: %.0f%% drawn; share by one alone %.5f, depth off %.5f, normals off %.5f",
                      cases[k].name, 100.0 * d.drawn / (double)hd.size(), d.one, d.depth, d.normal);
        expect(d.drawn > hd.size() / 4 && d.facing > d.drawn / 4 && d.one < 2e-4 && d.depth < 2e-3 &&
                   d.normal < 1e-2, b);
    }
    expect(!gpu->device().empty(), "still on the device");

    // As a dataset run calls it: several threads, the lens changing between
    // calls. Nothing of one view may reach another.
    std::vector<int> wrong(4, 0);
    std::vector<std::thread> pool;
    for (int t = 0; t < 4; t++)
        pool.emplace_back([&, t] {
            for (size_t j = 0; j < 3 * cases.size(); j++) {
                const size_t k = (j * 3 + (size_t)t) % cases.size();
                std::vector<float> d;
                std::vector<uint8_t> n;
                gpu->render(camera(cases[k], 0.7 + (double)k), cases[k].ray, d, n);
                wrong[(size_t)t] += d != depths[k] || n != normals[k];
            }
        });
    for (std::thread& t : pool) t.join();
    expect(wrong == std::vector<int>(4, 0), "four threads at once give the same maps");

    // A view of nothing, and one over the size the device was opened for.
    app::MapCamera away = camera(cases[0], 0.7);
    away.c2w[11] += 1000.0;
    std::vector<float> d;
    std::vector<uint8_t> n;
    gpu->render(away, false, d, n);
    expect(d == std::vector<float>(d.size(), 0.0f) && n == std::vector<uint8_t>(n.size(), 0), "nothing in view");
    scandepth::ScanDepthGpu huge;
    const std::string why = huge.open(cloud, size_t(1) << 40);
    expect(!why.empty(), "a map past the free memory is refused: " + why);

    // The device handed back and taken again, as two runs of the GUI do, and
    // then one that stops answering: the rest of the maps come from the host.
    gpu.reset();
    nn::shutdown();
    gpu = std::make_unique<app::MapRenderer>(cloud, 1024 * 1024);
    gpu->render(camera(cases[3], 3.7), cases[3].ray, d, n);
    expect(!gpu->device().empty() && d == depths[3] && n == normals[3], "the same maps after a shutdown");
    {
        const Gate gate(5);
        std::vector<float> hd, hn;
        app::render_depth_normal(cloud, camera(cases[3], 3.7), cases[3].ray, hd, hn);
        gpu->render(camera(cases[3], 3.7), cases[3].ray, d, n);
        expect(d == hd, "a device that fails leaves the map to the host");
        gpu->render(camera(cases[3], 3.7), cases[3].ray, d, n);
        expect(d == hd, "and the maps after it");
        gpu.reset();
    }
    nn::shutdown();
    std::printf("%s\n", g_failures ? "FAILED" : "PASSED");
    return g_failures;
}
