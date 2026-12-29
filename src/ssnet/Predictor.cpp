// The host side: the working size, the encoder's resize and normalization,
// the image branch's input, the head's readback and the geometry head's remap.
// Everything between is model/Network.cpp.

#include "ssnet/Ssnet.h"
#include "ssnet/model/Network.h"

#include "nn/Ops.h"
#include "nn/core/Error.h"
#include "nn/core/Log.h"
#include "nn/core/Parallel.h"
#include "nn/io/Resize.h"
#include "nn/io/StageDump.h"
#include "nn/vk/EmbeddedSpirv.h"
#include "nn/vk/Stream.h"

#include <algorithm>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <mutex>

NN_DECLARE_EMBEDDED_MODULES(ssnet)

namespace ssnet {
namespace {

using nn::DType;
using nn::Tensor;
namespace vk = nn::vk;

const float kMean[3] = {0.485f, 0.456f, 0.406f}, kStd[3] = {0.229f, 0.224f, 0.225f};

struct Size {
    int w = 0, h = 0;     // the working size, the head's
    int bw = 0, bh = 0;   // the image branch's: w and h, or half of them rounded up
    int we = 0, he = 0;   // the encoder's, on the patch grid
};

// Rounded half to even, as the reference's Python round() is.
int on_grid(int side) { return std::max(16, (int)std::nearbyint(side / 16.0) * 16); }

Size working_size(int width, int height, const Options& o) {
    double s = 1.0;
    if (o.max_side > 0 && std::max(width, height) > o.max_side)
        s = (double)o.max_side / std::max(width, height);
    Size z;
    for (int pass = 0;; ++pass) {
        z.w = std::max(1, (int)std::lround(width * s));
        z.h = std::max(1, (int)std::lround(height * s));
        z.bw = o.half ? (z.w + 1) / 2 : z.w;
        z.bh = o.half ? (z.h + 1) / 2 : z.h;
        z.we = on_grid(z.bw);
        z.he = on_grid(z.bh);
        const int64_t tokens = (int64_t)(z.we / 16) * (z.he / 16);
        if (o.max_tokens <= 0 || tokens <= o.max_tokens || tokens == 1 || pass == 32) break;
        s *= std::fmin(0.98, std::sqrt((double)o.max_tokens / (double)tokens));
    }
    return z;
}

float sigmoid(float x) { return 1.0f / (1.0f + std::exp(-x)); }

const nn::StageDump& stage_dump() {
    static const nn::StageDump dump("SSNET_DUMP");
    return dump;
}

// The reference's masked_median: a strided subset of at most ~65536 pixels,
// the lower middle value, 0 when nothing is geometry.
float masked_median(const float* raw, int w, int h, int C, int logd, int sky,
                    int valid) {
    const int s = std::max(1, (int)std::sqrt((double)w * h / 65536.0));
    std::vector<float> v;
    for (int y = s / 2; y < h; y += s)
        for (int x = s / 2; x < w; x += s) {
            const float* p = &raw[((size_t)y * w + x) * C];
            if (sigmoid(p[sky]) < 0.5f && sigmoid(p[valid]) > 0.5f) v.push_back(p[logd]);
        }
    if (v.empty()) return 0.0f;
    const size_t mid = (v.size() - 1) / 2;
    std::nth_element(v.begin(), v.begin() + (long)mid, v.end());
    return v[mid];
}

}  // namespace

namespace {

// `img` is the frame at the working size: `shrunk`, or with that empty the caller's.
Input prepare_working(const float* img, std::vector<float> shrunk, const Size& z, int out_w,
                      int out_h, const Options& opts) {
    if (!shrunk.empty()) img = shrunk.data();
    Input in;
    in.width = z.w;
    in.height = z.h;
    in.enc_width = z.we;
    in.enc_height = z.he;
    in.out_width = out_w;
    in.out_height = out_h;
    std::vector<float> padded, half;
    const float* branch = img;
    if (opts.half) {
        // The reference replicates the far edge of an odd side, then halves.
        const int wp = 2 * z.bw, hp = 2 * z.bh;
        const float* full = img;
        if (wp != z.w || hp != z.h) {
            padded.resize((size_t)wp * hp * 3);
            for (int y = 0; y < hp; ++y)
                for (int x = 0; x < wp; ++x)
                    std::copy_n(&img[((size_t)std::min(y, z.h - 1) * z.w + std::min(x, z.w - 1)) * 3],
                                3, &padded[((size_t)y * wp + x) * 3]);
            full = padded.data();
        }
        half = nn::resize_rgb_bilinear(full, wp, hp, z.bw, z.bh);
        branch = half.data();
        in.half_width = z.bw;
        in.half_height = z.bh;
        // pixel_unshuffle's order: channel * 4 + dy * 2 + dx.
        in.pixels.resize((size_t)z.bw * z.bh * 12);
        float* px = in.pixels.data();
        nn::parallel_for(z.bh, [&, px, full](int64_t y0, int64_t y1) {
            for (int64_t y = y0; y < y1; ++y)
                for (int x = 0; x < z.bw; ++x)
                    for (int c = 0; c < 3; ++c)
                        for (int d = 0; d < 4; ++d) {
                            const size_t at = ((size_t)(2 * y + d / 2) * wp + 2 * x + d % 2) * 3 + c;
                            px[((size_t)y * z.bw + x) * 12 + c * 4 + d] = (full[at] - 0.5f) * 4.0f;
                        }
        });
    }
    in.encoder = z.we == z.bw && z.he == z.bh
                     ? std::vector<float>(branch, branch + (size_t)z.bw * z.bh * 3)
                     : nn::resize_rgb_bilinear(branch, z.bw, z.bh, z.we, z.he);
    float* enc = in.encoder.data();
    nn::parallel_for((int64_t)z.he * z.we, [enc](int64_t lo, int64_t hi) {
        for (int64_t p = lo; p < hi; ++p)
            for (int c = 0; c < 3; ++c) enc[p * 3 + c] = (enc[p * 3 + c] - kMean[c]) / kStd[c];
    }, /*min_chunk=*/16384);
    // rgb * 2 - 1 and torch.linspace(-1, 1) over each axis.
    const int bw = z.bw, bh = z.bh;
    in.detail.resize((size_t)bw * bh * 5);
    nn::parallel_for(bh, [&](int64_t y0, int64_t y1) {
        for (int64_t y = y0; y < y1; ++y) {
            const float gy = bh > 1 ? -1.0f + 2.0f * (float)y / (float)(bh - 1) : -1.0f;
            for (int x = 0; x < bw; ++x) {
                const size_t i = (size_t)y * bw + x;
                float* d = &in.detail[i * 5];
                for (int c = 0; c < 3; ++c) d[c] = branch[i * 3 + c] * 2.0f - 1.0f;
                d[3] = bw > 1 ? -1.0f + 2.0f * (float)x / (float)(bw - 1) : -1.0f;
                d[4] = gy;
            }
        }
    });
    if (stage_dump().on()) {
        if (shrunk.empty()) in.rgb.assign(img, img + (size_t)z.w * z.h * 3);
        else in.rgb = std::move(shrunk);
    }
    return in;
}

}  // namespace

Input prepare(const float* rgb, int width, int height, int out_w, int out_h,
              const Options& opts) {
    NN_CHECK(rgb && width > 0 && height > 0 && out_w > 0 && out_h > 0,
             "ssnet: an empty image or output size");
    const Size z = working_size(width, height, opts);
    if (z.w == width && z.h == height) return prepare_working(rgb, {}, z, out_w, out_h, opts);
    return prepare_working(nullptr, nn::resize_rgb_bilinear(rgb, width, height, z.w, z.h), z,
                           out_w, out_h, opts);
}

Input prepare(const uint8_t* rgb, int width, int height, int out_w, int out_h,
              const Options& opts) {
    NN_CHECK(rgb && width > 0 && height > 0 && out_w > 0 && out_h > 0,
             "ssnet: an empty image or output size");
    const Size z = working_size(width, height, opts);
    std::vector<float> img;
    if (z.w == width && z.h == height) {
        img.resize((size_t)width * height * 3);
        for (size_t i = 0; i < img.size(); ++i) img[i] = rgb[i] * (1.0f / 255.0f);
    } else {
        img = nn::resize_rgb_bilinear(rgb, width, height, z.w, z.h);
    }
    return prepare_working(nullptr, std::move(img), z, out_w, out_h, opts);
}

namespace {

// A host buffer the device copies one pass's head into. Taken and released on
// any thread; allocated and freed only on the thread that submits.
struct Slot {
    vk::DevicePtr addr = 0;
    void* map = nullptr;
    uint64_t bytes = 0;
    bool busy = false;
};

struct Readback {
    std::mutex mu;
    std::condition_variable idle;
    std::vector<std::unique_ptr<Slot>> slots;

    void release(Slot* s) {
        {
            std::lock_guard<std::mutex> lock(mu);
            s->busy = false;
        }
        idle.notify_all();
    }
};

}  // namespace

namespace {

// ssnet.slang's parameters, field for field.
struct MaskPlanesParams {
    uint64_t out, x, picks;
    uint32_t Ho, Wo, Hi, Wi, C, K, plane_words, groups_per_row;
};
struct NormalBytesParams {
    uint64_t out, x;
    uint32_t Ho, Wo, Hi, Wi, C, nrm, sky, valid, groups_per_row;
};

// What a pass reads back besides, or instead of, forward()'s floats.
struct Extra {
    std::vector<MaskPick> picks;  // a byte plane each (ssnet.slang's mask_planes)
    int normal = -1;              // the 8-bit normal map from this channel on
    int sky = 0, valid = 0;       // ... and its mask's two
    bool floats = true;           // `channels` as floats at all
};

}  // namespace

struct Pending::Data {
    Readback* readback = nullptr;
    Slot* slot = nullptr;
    VkSemaphore timeline = VK_NULL_HANDLE;
    uint64_t value = 0;
    Size z;
    int out_w = 0, out_h = 0;
    std::vector<int> channels;       // the head's, in the slot's order
    std::vector<int> wanted;         // of those, what forward() returns
    bool work = false, out = false;  // the slot holds [z.h, z.w, K], then [out_h, out_w, K]
    std::vector<MaskPick> picks;     // ... then an [out_h, out_w] byte plane each
    bool normal = false;             // ... then the RGB normal map, padded to 4 pixels
    bool scale = false;              // ... then the log scale
    bool geometry = false;
    GeometryOptions opts;
    std::vector<float> rgb;          // for SSNET_DUMP

    size_t floatBytes() const {
        const size_t K = channels.size();
        return ((work ? (size_t)z.w * z.h * K : 0) + (out ? (size_t)out_w * out_h * K : 0)) * 4;
    }
    size_t planeBytes() const { return ((size_t)out_w * out_h + 3) / 4 * 4; }
    const float* workData() const { return work ? (const float*)slot->map : nullptr; }
    const float* outData() const {
        if (!out) return workData();
        return (const float*)slot->map + (work ? (size_t)z.w * z.h * channels.size() : 0);
    }
    size_t normalBytes() const { return normal ? ((size_t)out_w * out_h + 3) / 4 * 12 : 0; }
    const uint8_t* plane(size_t j) const {
        return (const uint8_t*)slot->map + floatBytes() + j * planeBytes();
    }
    const uint8_t* normalData() const { return plane(picks.size()); }
    float scaleValue() const {
        if (!scale) return 0.0f;
        float v;
        std::memcpy(&v, normalData() + normalBytes(), sizeof v);
        return v;
    }
    void wait() const { vk::wait_timeline(timeline, value); }

    ~Data() {
        if (!slot) return;
        // The device may still be writing into the slot.
        try {
            if (timeline) wait();
        } catch (const std::exception& e) {
            NN_LOG_ERROR("[ssnet] %s\n", e.what());
        }
        readback->release(slot);
    }
};

Pending::Pending() = default;
Pending::~Pending() = default;
Pending::Pending(Pending&&) noexcept = default;
Pending& Pending::operator=(Pending&&) noexcept = default;

struct Predictor::Impl {
    Network net;
    Readback readback;

    void acquire(Pending::Data& d, uint64_t bytes);
    void freeSlots();
    Pending submit(const Input& in, std::vector<int> channels, bool keep_work,
                   const Extra& extra = Extra());
    // Waits for the pass and writes SSNET_DUMP's files.
    void take(const Pending::Data& d) const;
};

void Predictor::Impl::acquire(Pending::Data& d, uint64_t bytes) {
    std::unique_lock<std::mutex> lock(readback.mu);
    Slot* undersized = nullptr;
    for (const auto& s : readback.slots) {
        if (s->busy) continue;
        if (s->bytes >= bytes) {
            s->busy = true;
            d.slot = s.get();
            return;
        }
        undersized = s.get();
    }
    Slot* s = undersized;
    if (!s) {
        readback.slots.push_back(std::make_unique<Slot>());
        s = readback.slots.back().get();
    }
    s->busy = true;
    d.slot = s;
    lock.unlock();
    const vk::DevicePtr old = s->addr;
    s->addr = 0;
    s->map = nullptr;
    s->bytes = 0;
    if (old) vk::Allocator::get().free(old);
    s->addr = vk::Allocator::get().allocHost(bytes, &s->map, "ssnet.readback",
                                            /*prefer_cached=*/true);
    s->bytes = bytes;
}

void Predictor::Impl::freeSlots() {
    std::unique_lock<std::mutex> lock(readback.mu);
    readback.idle.wait(lock, [&] {
        for (const auto& s : readback.slots)
            if (s->busy) return false;
        return true;
    });
    for (const auto& s : readback.slots)
        if (s->addr) vk::Allocator::get().free(s->addr);
    readback.slots.clear();
}

Pending Predictor::Impl::submit(const Input& in, std::vector<int> pick, bool keep_work,
                                const Extra& extra) {
    NN_CHECK(net.loaded, "ssnet: no model loaded");
    const bool half = net.refiner.loaded;
    NN_CHECK(half == (in.half_width > 0),
             half ? "ssnet: a fast pack's input comes from Predictor::prepare"
                  : "ssnet: a half-size input for a full-size pack");
    Size z;
    z.w = in.width;
    z.h = in.height;
    z.bw = half ? in.half_width : in.width;
    z.bh = half ? in.half_height : in.height;
    z.we = in.enc_width;
    z.he = in.enc_height;
    const int64_t branch = (int64_t)z.bw * z.bh;
    NN_CHECK(z.w > 0 && z.h > 0 && in.out_width > 0 && in.out_height > 0 &&
                 in.encoder.size() == (size_t)z.we * z.he * 3 &&
                 in.detail.size() == (size_t)branch * 5 &&
                 in.pixels.size() == (size_t)(half ? branch * 12 : 0),
             "ssnet: an input prepare() did not make");
    const int out_w = in.out_width, out_h = in.out_height;

    const int C = net.channels;
    const std::vector<MaskPick>& picks = extra.picks;
    for (const MaskPick& m : picks)
        NN_CHECK(m.channel >= 0 && m.channel < C, "ssnet: a mask's channel must be below %d", C);
    NN_CHECK(extra.normal < 0 || (extra.normal + 3 <= C && extra.sky >= 0 && extra.sky < C &&
                                  extra.valid >= 0 && extra.valid < C),
             "ssnet: the normal map's channels must be below %d", C);
    for (size_t i = 0; i < pick.size(); ++i)
        NN_CHECK(pick[i] >= 0 && pick[i] < C && (i == 0 || pick[i] > pick[i - 1]),
                 "ssnet: head channels must be ascending, below %d", C);
    std::vector<int> every((size_t)C);
    for (int c = 0; c < C; ++c) every[(size_t)c] = c;
    if (pick.empty()) pick = every;
    std::vector<int> wanted = pick;
    // The dump is every channel at the working size.
    const nn::StageDump& dump = stage_dump();
    if (dump.on()) {
        pick = every;
        keep_work = true;
    }
    const bool all = (int)pick.size() == C;
    const int64_t K = (int64_t)pick.size();
    const bool resize = out_w != z.w || out_h != z.h;
    const bool work = keep_work || (!resize && extra.floats);
    const bool out_floats = resize && extra.floats;

    auto bytes = [](int64_t floats) { return vk::Arena::alignedBytes((uint64_t)floats * 4); };
    const int64_t pixels = (int64_t)z.h * z.w, out_pixels = (int64_t)out_h * out_w;
    const uint64_t inputs = bytes((int64_t)z.he * z.we * 3) + bytes(branch * 5) +
                            (half ? bytes(branch * 12) : 0) + bytes(pixels * C) + bytes(1);
    const uint64_t plan = half ? net.planHalfArena(z.he, z.we, z.bh, z.bw, z.h, z.w)
                               : net.planArena(z.he, z.we, z.h, z.w);
    const uint64_t plane_bytes = ((uint64_t)out_pixels + 3) / 4 * 4;
    const uint64_t normal_bytes = extra.normal >= 0 ? ((uint64_t)out_pixels + 3) / 4 * 12 : 0;
    const uint64_t picked =
        (!all && (work || out_floats) ? bytes(pixels * K) : 0) +
        (out_floats ? bytes(out_pixels * K) : 0) +
        (picks.empty() ? 0
                       : vk::Arena::alignedBytes(picks.size() * plane_bytes) +
                             vk::Arena::alignedBytes(picks.size() * 8)) +
        (normal_bytes ? vk::Arena::alignedBytes(normal_bytes) : 0);
    const uint64_t after = std::max(plan, picked);
    // The plan is exact to the byte where measured; the margin is for a kernel
    // that starts taking scratch.
    net.arena.reserve(inputs + after + after / 32 + (8ull << 20));
    const uint64_t cap = net.arena.capacity();

    Pending pass;
    pass.d_.reset(new Pending::Data());
    Pending::Data& d = *pass.d_;
    d.readback = &readback;
    d.z = z;
    d.out_w = out_w;
    d.out_h = out_h;
    d.work = work;
    d.out = out_floats;
    d.picks = picks;
    d.normal = extra.normal >= 0;
    d.scale = net.scale_head;
    d.channels = std::move(pick);
    d.wanted = std::move(wanted);
    if (dump.on()) d.rgb = in.rgb;
    acquire(d, ((work ? pixels * K : 0) + (out_floats ? out_pixels * K : 0) + 1) * 4 +
                   picks.size() * plane_bytes + normal_bytes);
    vk::Stream& st = vk::Stream::get();
    try {
        vk::ArenaScope scope(net.arena);
        Tensor vit = nn::arena_tensor(net.arena, DType::F32, z.he, z.we, 3, 1, 3);
        Tensor det = nn::arena_tensor(net.arena, DType::F32, z.bh, z.bw, 5, 1, 3);
        Tensor pix = half ? nn::arena_tensor(net.arena, DType::F32, branch, 12) : Tensor();
        Tensor raw = nn::arena_tensor(net.arena, DType::F32, z.h, z.w, C, 1, 3);
        Tensor scale = nn::arena_tensor(net.arena, DType::F32, 1);
        nn::tensor_from_host(vit, in.encoder.data(), (int64_t)in.encoder.size());
        nn::tensor_from_host(det, in.detail.data(), (int64_t)in.detail.size());
        const Tensor sc = net.scale_head ? scale : Tensor();
        if (half) {
            nn::tensor_from_host(pix, in.pixels.data(), (int64_t)in.pixels.size());
            net.forwardHalf(vit, det, pix, raw, sc);
        } else {
            net.forward(vit, det, raw, sc);
        }
        Tensor head = raw;
        if (!all && (work || out_floats)) {
            // Runs of adjacent channels, one copy each.
            head = nn::arena_tensor(net.arena, DType::F32, z.h, z.w, K, 1, 3);
            for (int64_t i = 0; i < K;) {
                int64_t n = 1;
                while (i + n < K && d.channels[(size_t)(i + n)] == d.channels[(size_t)i] + n) ++n;
                const Tensor from(raw.ptr + (uint64_t)d.channels[(size_t)i] * 4, DType::F32,
                                  pixels * C);
                const Tensor to(head.ptr + (uint64_t)i * 4, DType::F32, pixels * K);
                nn::strided_copy(to, from, pixels, n, C, K);
                i += n;
            }
        }
        uint64_t at = d.slot->addr;
        if (work) {
            st.copy(at, head.ptr, (VkDeviceSize)(pixels * K * 4));
            at += (uint64_t)(pixels * K * 4);
        }
        if (out_floats) {
            Tensor out = nn::arena_tensor(net.arena, DType::F32, out_h, out_w, K, 1, 3);
            nn::resize_bilinear(out, head);
            st.copy(at, out.ptr, (VkDeviceSize)(out_pixels * K * 4));
            at += (uint64_t)(out_pixels * K * 4);
        }
        if (!picks.empty()) {
            std::vector<uint32_t> table;
            for (const MaskPick& m : picks) {
                uint32_t bits;
                std::memcpy(&bits, &m.logit, sizeof bits);
                table.push_back((uint32_t)m.channel | (m.below ? 1u << 31 : 0u));
                table.push_back(bits);
            }
            Tensor tab = nn::arena_tensor(net.arena, DType::I32, (int64_t)table.size());
            Tensor masks = nn::arena_tensor(net.arena, DType::U8,
                                            (int64_t)(picks.size() * plane_bytes));
            st.upload(tab.ptr, table.data(), table.size() * sizeof(uint32_t));
            MaskPlanesParams mp{};
            mp.out = masks.ptr;
            mp.x = raw.ptr;
            mp.picks = tab.ptr;
            mp.Ho = (uint32_t)out_h;
            mp.Wo = (uint32_t)out_w;
            mp.Hi = (uint32_t)z.h;
            mp.Wi = (uint32_t)z.w;
            mp.C = (uint32_t)C;
            mp.K = (uint32_t)picks.size();
            mp.plane_words = (uint32_t)(plane_bytes / 4);
            st.dispatchFlat("ssnet.mask_planes", vk::SpecList{}, (int64_t)mp.plane_words, 256,
                            &mp, sizeof(mp), &mp.groups_per_row);
            st.copy(at, masks.ptr, (VkDeviceSize)(picks.size() * plane_bytes));
            at += picks.size() * plane_bytes;
        }
        if (normal_bytes) {
            Tensor rgb = nn::arena_tensor(net.arena, DType::U8, (int64_t)normal_bytes);
            NormalBytesParams np{};
            np.out = rgb.ptr;
            np.x = raw.ptr;
            np.Ho = (uint32_t)out_h;
            np.Wo = (uint32_t)out_w;
            np.Hi = (uint32_t)z.h;
            np.Wi = (uint32_t)z.w;
            np.C = (uint32_t)C;
            np.nrm = (uint32_t)extra.normal;
            np.sky = (uint32_t)extra.sky;
            np.valid = (uint32_t)extra.valid;
            st.dispatchFlat("ssnet.normal_bytes", vk::SpecList{}, (out_pixels + 3) / 4, 256, &np,
                            sizeof(np), &np.groups_per_row);
            st.copy(at, rgb.ptr, (VkDeviceSize)normal_bytes);
            at += normal_bytes;
        }
        if (net.scale_head) st.copy(at, scale.ptr, 4);
        st.flush();
        d.timeline = st.timeline();
        d.value = st.lastSubmitted();
    } catch (...) {
        // A partial pass can have queued copies before it gets a timeline value.
        st.drain();
        throw;
    }
    NN_CHECK(net.arena.capacity() == cap,
             "ssnet: the arena grew from %.0f to %.0f MB mid-pass; planArena is wrong",
             (double)cap / 1e6, (double)net.arena.capacity() / 1e6);
    NN_LOG_DEBUG("[ssnet] %dx%d (encoder %dx%d): arena peak %.0f of %.0f MB\n", z.w, z.h, z.we,
                 z.he, (double)net.arena.highWater() / 1e6, (double)cap / 1e6);
    return pass;
}

void Predictor::Impl::take(const Pending::Data& d) const {
    d.wait();
    const nn::StageDump& dump = stage_dump();
    if (!dump.on()) return;
    const Size& z = d.z;
    if (!d.rgb.empty()) dump.host("rgb", d.rgb.data(), {1, z.h, z.w, 3});
    dump.host("raw", d.workData(), {1, z.h, z.w, (int)d.channels.size()});
    const float scale = d.scaleValue();
    dump.host("scale", &scale, {1});
}

Predictor::Predictor() : impl_(new Impl) {}
Predictor::~Predictor() { unload(); }

void Predictor::load(const std::string& id_or_path, const std::string& refiner) {
    NN_ENSURE_EMBEDDED_MODULES(ssnet);
    unload();
    std::string path = resolve_model(id_or_path), head;
    if (!refiner.empty()) {
        head = resolve_model(refiner);
    } else if (std::string base = resolve_base(path); !base.empty()) {
        head = path;
        path = std::move(base);
    }
    try {
        impl_->net.load(path);
        if (!head.empty()) impl_->net.loadRefiner(head);
    } catch (...) {
        impl_->net.release();
        throw;
    }
}

bool Predictor::loaded() const { return impl_->net.loaded; }
bool Predictor::fast() const { return impl_->net.refiner.loaded; }

Input Predictor::prepare(const float* rgb, int width, int height, int out_w, int out_h,
                         Options opts) const {
    opts.half = fast();
    return ssnet::prepare(rgb, width, height, out_w, out_h, opts);
}

Input Predictor::prepare(const uint8_t* rgb, int width, int height, int out_w, int out_h,
                         Options opts) const {
    opts.half = fast();
    return ssnet::prepare(rgb, width, height, out_w, out_h, opts);
}

void Predictor::unload() {
    impl_->freeSlots();
    if (!impl_->net.loaded) return;
    vk::Stream::get().drain();
    impl_->net.release();
}

uint64_t Predictor::deviceBytes() const { return impl_->net.w.deviceBytes(); }
Task Predictor::task() const { return impl_->net.task; }
const std::vector<Output>& Predictor::outputs() const { return impl_->net.outputs; }
int Predictor::channels() const { return impl_->net.channels; }

const Output* Predictor::output(const std::string& name) const {
    for (const Output& o : impl_->net.outputs)
        if (o.name == name) return &o;
    return nullptr;
}

std::vector<float> Predictor::forward(const Input& in) { return forward(submit(in)); }

std::vector<float> Predictor::forward(const float* rgb, int width, int height, int out_w,
                                      int out_h, const Options& opts) {
    return forward(prepare(rgb, width, height, out_w, out_h, opts));
}

Pending Predictor::submit(const Input& in, std::vector<int> channels) {
    return impl_->submit(in, std::move(channels), false);
}

std::vector<float> Predictor::forward(Pending&& pass) const {
    NN_CHECK(pass.valid() && pass.d_->picks.empty(),
             "ssnet: forward() of a pass already taken, or of submitMasks()");
    const Pending p = std::move(pass);
    const Pending::Data& d = *p.d_;
    impl_->take(d);
    const size_t n = d.out ? (size_t)d.out_w * d.out_h : (size_t)d.z.w * d.z.h;
    const size_t C = d.channels.size(), K = d.wanted.size();
    const float* src = d.outData();
    if (K == C) return std::vector<float>(src, src + n * C);
    // Only under SSNET_DUMP, which reads every channel back.
    std::vector<float> out(n * K);
    for (size_t k = 0; k < K; ++k) {
        const size_t c = (size_t)(std::find(d.channels.begin(), d.channels.end(), d.wanted[k]) -
                                  d.channels.begin());
        for (size_t i = 0; i < n; ++i) out[i * K + k] = src[i * C + c];
    }
    return out;
}

Pending Predictor::submitMasks(const Input& in, const std::vector<MaskPick>& picks) {
    NN_CHECK(!picks.empty(), "ssnet: submitMasks() with nothing to mask");
    Extra extra;
    extra.picks = picks;
    extra.floats = false;
    return impl_->submit(in, {}, false, extra);
}

std::vector<std::vector<uint8_t>> Predictor::masks(Pending&& pass) const {
    NN_CHECK(pass.valid() && !pass.d_->picks.empty(),
             "ssnet: masks() of a pass already taken, or not from submitMasks()");
    const Pending p = std::move(pass);
    const Pending::Data& d = *p.d_;
    impl_->take(d);
    const size_t n = (size_t)d.out_w * d.out_h;
    std::vector<std::vector<uint8_t>> out(d.picks.size());
    nn::parallel_for((int64_t)out.size(), [&](int64_t lo, int64_t hi) {
        for (int64_t j = lo; j < hi; ++j) {
            const uint8_t* src = d.plane((size_t)j);
            out[(size_t)j].assign(src, src + n);
        }
    }, /*min_chunk=*/1);
    return out;
}

Geometry Predictor::geometry(const float* rgb, int width, int height, int out_w, int out_h,
                             const GeometryOptions& opts) {
    return geometry(prepare(rgb, width, height, out_w, out_h, opts), opts);
}

Geometry Predictor::geometry(const Input& in, const GeometryOptions& opts) {
    return geometry(submitGeometry(in, opts));
}

namespace {

struct GeometryChannels {
    int ray = 0, nrm = 0, logd = 0, sky = 0, valid = 0;
};

GeometryChannels geometry_channels(const Predictor& p) {
    NN_CHECK(p.loaded() && p.task() == Task::Geometry, "ssnet: no geometry model loaded");
    auto need = [&](const char* name, int channels) {
        const Output* o = p.output(name);
        NN_CHECK(o && o->channels == channels, "ssnet: this geometry pack has no %d-channel %s",
                 channels, name);
        return o->first;
    };
    return {need("rays", 3), need("normal", 3), need("logd", 1), need("sky", 1),
            need("valid", 1)};
}

}  // namespace

Pending Predictor::submitGeometry(const Input& in, const GeometryOptions& opts) {
    const GeometryChannels g = geometry_channels(*this);
    Extra extra;
    const bool bytes = opts.want_normal && opts.normal_bytes;
    if (bytes) {
        extra.normal = g.nrm;
        extra.sky = g.sky;
        extra.valid = g.valid;
    }
    // The mask's two, and logd for the median, with any float map; rays only
    // for a z-depth without a focal.
    std::vector<int> pick = {g.logd, g.sky, g.valid};
    if (opts.want_normal && !bytes) pick.insert(pick.end(), {g.nrm, g.nrm + 1, g.nrm + 2});
    if (opts.want_depth && !opts.distance && opts.fx <= 0.0)
        pick.insert(pick.end(), {g.ray, g.ray + 1, g.ray + 2});
    std::sort(pick.begin(), pick.end());
    extra.floats = opts.want_depth || !bytes;
    Pending p = impl_->submit(in, std::move(pick), extra.floats, extra);
    p.d_->geometry = true;
    p.d_->opts = opts;
    return p;
}

Geometry Predictor::geometry(Pending&& pass) const {
    NN_CHECK(pass.valid() && pass.d_->geometry, "ssnet: geometry() takes a submitGeometry() pass");
    const Pending p = std::move(pass);
    const Pending::Data& d = *p.d_;
    const GeometryOptions& opts = d.opts;
    const GeometryChannels g = geometry_channels(*this);
    // Where each head channel is in the pass's, or -1.
    auto at = [&](int c) {
        const auto it = std::find(d.channels.begin(), d.channels.end(), c);
        return it == d.channels.end() ? -1 : (int)(it - d.channels.begin());
    };
    const int ray = at(g.ray), nrm = at(g.nrm), logd = at(g.logd), sky = at(g.sky),
              valid = at(g.valid);
    const int C = (int)d.channels.size();
    impl_->take(d);

    const int out_w = d.out_w, out_h = d.out_h;
    Geometry geo;
    geo.width = out_w;
    geo.height = out_h;
    geo.log_scale = d.scaleValue();
    const size_t n = (size_t)out_w * out_h;
    if (d.normal) geo.normal_bytes.assign(d.normalData(), d.normalData() + n * 3);
    if (!d.work && !d.out) return geo;
    geo.median = masked_median(d.workData(), d.z.w, d.z.h, C, logd, sky, valid);
    const float shift = geo.log_scale - geo.median;
    const float* out = d.outData();
    const bool want_normal = opts.want_normal && !d.normal;
    geo.mask.assign(n, 0.0f);
    if (opts.want_depth) geo.depth.assign(n, 0.0f);
    if (want_normal) geo.normal.assign(n * 3, 0.0f);
    const double cx = opts.cx >= 0.0 ? opts.cx : 0.5 * out_w;
    const double cy = opts.cy >= 0.0 ? opts.cy : 0.5 * out_h;
    const double fy = opts.fy > 0.0 ? opts.fy : opts.fx;
    nn::parallel_for(out_h, [&](int64_t y0, int64_t y1) {
        for (int64_t y = y0; y < y1; ++y)
            for (int x = 0; x < out_w; ++x) {
                const size_t i = (size_t)y * out_w + x;
                const float* v = &out[i * C];
                const float m = std::fmin(sigmoid(v[valid]), 1.0f - sigmoid(v[sky]));
                geo.mask[i] = m;
                if (m < 0.5f) continue;
                if (want_normal) {
                    // Offsets from the forward axis, normalized as F.normalize does.
                    const float a = v[nrm], b = v[nrm + 1], c = v[nrm + 2] - 1.0f;
                    const float inv = 1.0f / std::fmax(std::sqrt(a * a + b * b + c * c), 1e-12f);
                    geo.normal[i * 3] = a * inv;
                    geo.normal[i * 3 + 1] = b * inv;
                    geo.normal[i * 3 + 2] = c * inv;
                }
                if (!opts.want_depth) continue;
                float dist = std::exp(std::fmin(11.0f, std::fmax(-10.0f, v[logd] + shift)));
                if (!opts.distance) {
                    if (opts.fx > 0.0) {
                        const double u = (x + 0.5 - cx) / opts.fx, w = (y + 0.5 - cy) / fy;
                        dist = (float)(dist / std::sqrt(u * u + w * w + 1.0));
                    } else {
                        const float a = v[ray], b = v[ray + 1], c = v[ray + 2] + 1.0f;
                        const float z = c / std::fmax(std::sqrt(a * a + b * b + c * c), 1e-12f);
                        dist = z > 1e-6f ? dist * z : 0.0f;
                    }
                }
                geo.depth[i] = dist;
            }
    });
    return geo;
}

}  // namespace ssnet
