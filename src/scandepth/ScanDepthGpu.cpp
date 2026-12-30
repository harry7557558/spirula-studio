// ScanDepthGpu.cpp -- see ScanDepthGpu.h.

#include "scandepth/ScanDepthGpu.h"

#include "nn/core/Log.h"
#include "nn/vk/Context.h"
#include "nn/vk/EmbeddedSpirv.h"
#include "nn/vk/Stream.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <exception>

// Registered from the entry points, not a static initializer: ss_scandepth is
// a static archive (nn/vk/EmbeddedSpirv.h).
NN_DECLARE_EMBEDDED_MODULES(scandepth)

namespace scandepth {

namespace vk = nn::vk;

namespace {

// Must match the structs in shaders/scan_depth.slang.
constexpr uint32_t kScanChunk = 128;
constexpr uint32_t kNoPoint = 0x7F7FFFFF;
struct SplatParams {
    vk::DevicePtr xyz, chunks, front;
    float R[9], b[3];
    float fx, fy, cx, cy;
    float dist[8];
    float cos_reach;
    int32_t w, h;
    uint32_t ray_depth;
    int32_t max_footprint;
    uint32_t first, n_chunks, groups_per_row;
};
struct MapParams {
    vk::DevicePtr src, dst, other;
    int32_t w, h, r;
    float a, b;
    uint32_t ray_depth, groups_per_row;
};
struct RayParams {
    vk::DevicePtr rays;
    float fx, fy, cx, cy;
    float dist[8];
    int32_t w, h;
    uint32_t groups_per_row;
};

// A map's pixels hold depth, RGB normals, a second depth and a ray, in that
// order; the first two are what comes back.
constexpr uint64_t kPixelBytes = 4 + 4 + 4 + 12;
// Left to the desktop, other programs and the allocations of the driver.
constexpr uint64_t kHeadroom = 512ull << 20;
// A point projected, tested and written to a few pixels, in FLOPs.
constexpr double kPointWork = 8 * vk::Stream::kElemWork;

bool same_lens(const app::MapCamera& a, const app::MapCamera& b) {
    return a.model == b.model && a.tier == b.tier && a.width == b.width && a.height == b.height &&
           a.fx == b.fx && a.fy == b.fy && a.cx == b.cx && a.cy == b.cy &&
           std::equal(a.dist, a.dist + 8, b.dist);
}

}  // namespace

ScanDepthGpu::~ScanDepthGpu() { release(); }

void ScanDepthGpu::release() {
    _ready = false;
    if (!_xyz && !_maps && !_chunks) return;
    try {
        vk::Stream::get().drain();
        for (vk::DevicePtr p : {_xyz, _maps, _chunks})
            if (p) vk::device_free(p);
    } catch (...) {}
    _xyz = _maps = _chunks = 0;
    _chunk_cap = 0;
}

std::string ScanDepthGpu::open(const app::ScanCloud& cloud, size_t max_pixels) {
    std::lock_guard<std::mutex> lk(_mu);
    release();
    if (cloud.size() == 0 || max_pixels == 0) return "nothing to draw";
    try {
        NN_ENSURE_EMBEDDED_MODULES(scandepth);
        const vk::Context& ctx = vk::Context::get();
        if (std::strcmp(ctx.info().type, "cpu") == 0) return ctx.info().name + " is a software device";
        const uint64_t points = (uint64_t)cloud.xyz.size() * 4;
        // A shader's reach past one pointer; nn/README.md, rule 7.
        if (points >= 1ull << 32) return "the scan is past 4 GiB";
        const uint64_t need = points + max_pixels * kPixelBytes;
        const spirula::vkmemory::Budget b = ctx.memoryBudget();
        const uint64_t room = b.budget_bytes ? b.available_bytes : ctx.info().vram_bytes / 2;
        if (need + kHeadroom > room)
            return std::to_string((need + kHeadroom) >> 20) + " MB needed, " + std::to_string(room >> 20) +
                   " MB free on " + ctx.info().name;
        _max_pixels = (max_pixels + 3) & ~size_t(3);
        _xyz = vk::device_alloc(points, "scan_depth.points");
        _maps = vk::device_alloc(_max_pixels * kPixelBytes, "scan_depth.maps");
        vk::Stream::get().upload(_xyz, cloud.xyz.data(), points);
        vk::Stream::get().flush();
        _have_rays = false;
        _ready = true;
        return "";
    } catch (const std::exception& e) {
        release();
        return e.what();
    }
}

std::string ScanDepthGpu::device_name() const { return vk::Context::get().info().name; }

bool ScanDepthGpu::render(const app::MapCamera& cam, double reach, const app::MapPose& pose,
                          const std::vector<app::CellDraw>& cells, bool ray_depth,
                          std::vector<float>& depth, std::vector<uint8_t>& normal) {
    const size_t n = (size_t)cam.width * cam.height;
    // Four words each, `Chunk` in the shader.
    std::vector<uint32_t> chunks;
    for (const app::CellDraw& c : cells) {
        const uint32_t drawn = (c.end - c.begin + c.stride - 1) / c.stride;
        uint32_t spacing;
        std::memcpy(&spacing, &c.spacing, 4);
        for (uint32_t k = 0; k < drawn; k += kScanChunk)
            chunks.insert(chunks.end(), {c.begin + k * c.stride, std::min(kScanChunk, drawn - k), c.stride, spacing});
    }
    depth.resize(n);
    normal.resize(n * 3);
    std::lock_guard<std::mutex> lk(_mu);
    if (!_ready || n > _max_pixels) return false;
    try {
        draw(cam, reach, pose, chunks, ray_depth);
        vk::Stream& s = vk::Stream::get();
        s.download(depth.data(), _maps, n * 4);
        s.download(normal.data(), _maps + _max_pixels * 4, n * 3);
        return true;
    } catch (const std::exception& e) {
        NN_LOG_ERROR("scan maps: %s; the rest are drawn on the CPU\n", e.what());
        release();
        return false;
    }
}

void ScanDepthGpu::draw(const app::MapCamera& cam, double reach, const app::MapPose& pose,
                        const std::vector<uint32_t>& chunks, bool ray_depth) {
    vk::Stream& s = vk::Stream::get();
    const int64_t n = (int64_t)cam.width * cam.height;
    const vk::SpecList lens{(uint32_t)cam.model, (uint32_t)cam.tier};
    const vk::DevicePtr a = _maps, rgb = _maps + _max_pixels * 4, b = _maps + _max_pixels * 8,
                        rays = _maps + _max_pixels * 12;

    if (!_have_rays || !same_lens(_lens, cam)) {
        RayParams p{rays, (float)cam.fx, (float)cam.fy, (float)cam.cx, (float)cam.cy, {}, cam.width, cam.height, 0};
        std::copy(cam.dist, cam.dist + 8, p.dist);
        s.dispatchFlat("scan_depth.rays", lens, n, 256, &p, sizeof(p), &p.groups_per_row,
                       (double)n * 8 * vk::Stream::kElemWork);
        _lens = cam;
        _have_rays = true;
    }

    // The front goes where the filters' second map does: the show-through
    // filter is the last to read it.
    s.fill(b, kNoPoint, (VkDeviceSize)n * 4);
    const uint32_t n_chunks = (uint32_t)(chunks.size() / 4);
    if (n_chunks) {
        if (_chunk_cap < chunks.size() * 4) {
            if (_chunks) vk::device_free(_chunks);
            _chunks = 0;
            _chunk_cap = std::max<uint64_t>(chunks.size() * 6, 1 << 20) & ~3ull;
            _chunks = vk::device_alloc(_chunk_cap, "scan_depth.chunks");
        }
        s.upload(_chunks, chunks.data(), chunks.size() * 4);
    }
    SplatParams p{};
    p.xyz = _xyz;
    p.chunks = _chunks;
    p.front = b;
    for (int k = 0; k < 9; k++) p.R[k] = (float)pose.R[k];
    for (int k = 0; k < 3; k++) p.b[k] = (float)pose.b[k];
    p.fx = (float)cam.fx;
    p.fy = (float)cam.fy;
    p.cx = (float)cam.cx;
    p.cy = (float)cam.cy;
    std::copy(cam.dist, cam.dist + 8, p.dist);
    p.cos_reach = reach < 3.14159 ? (float)std::cos(reach) : -2.0f;
    p.w = cam.width;
    p.h = cam.height;
    p.ray_depth = ray_depth;
    p.max_footprint = app::maprule::kMaxFootprint;
    // Split to what one submission may carry (core/SubmitBudget.h).
    const double chunk_work = kScanChunk * kPointWork;
    for (uint32_t at = 0; at < n_chunks;) {
        const double most = std::max(256.0, s.workCap("scan_depth.splat", lens) / chunk_work);
        p.first = at;
        p.n_chunks = (uint32_t)std::min<double>(most, n_chunks - at);
        const vk::Stream::Fold f = vk::Stream::fold1D((int64_t)p.n_chunks * kScanChunk, kScanChunk);
        p.groups_per_row = f.per_row;
        s.dispatchBig("scan_depth.splat", lens, f.per_row, f.rows, 1, &p, sizeof(p), p.n_chunks * chunk_work);
        at += p.n_chunks;
    }

    // `rgb` is free until the normals, so the row minima go there.
    MapParams m{b, rgb, 0, cam.width, cam.height, app::map_stencil(cam.width, cam.height), 0, 0, ray_depth, 0};
    const auto pass = [&](const char* entry, vk::DevicePtr src, vk::DevicePtr dst, vk::DevicePtr other,
                          float x, float y, int64_t threads) {
        m.src = src;
        m.dst = dst;
        m.other = vk::or_fallback(other);
        m.a = x;
        m.b = y;
        s.dispatchFlat(entry, lens, threads, 256, &m, sizeof(m), &m.groups_per_row);
    };
    pass("scan_depth.near_rows", b, rgb, 0, 0, 0, n);
    pass("scan_depth.show_through", rgb, a, b, app::maprule::kBleedRatio, app::maprule::kBleedSlack, n);
    static_assert(app::maprule::kFillPasses % 2 == 0, "the last pass must land in the map that is read back");
    for (int k = 0; k < app::maprule::kFillPasses; k++)
        pass("scan_depth.fill", k % 2 ? b : a, k % 2 ? a : b, 0, app::maprule::kFillSpread,
             (float)app::maprule::kFillNeighbours, n);
    pass("scan_depth.normals", a, rgb, rays, app::maprule::kNormalSpread, 0, (n + 3) / 4);
}

}  // namespace scandepth
