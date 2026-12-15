// The host side: the working size, the encoder's resize and normalization,
// the image branch's input, and the geometry head's remap. Everything between
// is model/Network.cpp.

#include "ssnet/Ssnet.h"
#include "ssnet/model/Network.h"

#include "nn/Ops.h"
#include "nn/core/Error.h"
#include "nn/core/Log.h"
#include "nn/core/Parallel.h"
#include "nn/io/Resize.h"
#include "nn/io/StageDump.h"
#include "nn/vk/Stream.h"

#include <algorithm>
#include <cmath>

namespace ssnet {
namespace {

using nn::DType;
using nn::Tensor;
namespace vk = nn::vk;

const float kMean[3] = {0.485f, 0.456f, 0.406f}, kStd[3] = {0.229f, 0.224f, 0.225f};

struct Size {
    int w = 0, h = 0;     // the network's input and output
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
        z.we = on_grid(z.w);
        z.he = on_grid(z.h);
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
float masked_median(const std::vector<float>& raw, int w, int h, int C, int logd, int sky,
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

Input prepare(const float* rgb, int width, int height, int out_w, int out_h,
              const Options& opts) {
    NN_CHECK(rgb && width > 0 && height > 0 && out_w > 0 && out_h > 0,
             "ssnet: an empty image or output size");
    const Size z = working_size(width, height, opts);
    Input in;
    in.width = z.w;
    in.height = z.h;
    in.enc_width = z.we;
    in.enc_height = z.he;
    in.out_width = out_w;
    in.out_height = out_h;
    std::vector<float> shrunk;
    const float* img = rgb;
    if (z.w != width || z.h != height) {
        shrunk = nn::resize_rgb_bilinear(rgb, width, height, z.w, z.h);
        img = shrunk.data();
    }
    in.encoder = z.we == z.w && z.he == z.h
                     ? std::vector<float>(img, img + (size_t)z.w * z.h * 3)
                     : nn::resize_rgb_bilinear(img, z.w, z.h, z.we, z.he);
    float* enc = in.encoder.data();
    nn::parallel_for((int64_t)z.he * z.we, [enc](int64_t lo, int64_t hi) {
        for (int64_t p = lo; p < hi; ++p)
            for (int c = 0; c < 3; ++c) enc[p * 3 + c] = (enc[p * 3 + c] - kMean[c]) / kStd[c];
    }, /*min_chunk=*/16384);
    // rgb * 2 - 1 and torch.linspace(-1, 1) over each axis.
    in.detail.resize((size_t)z.w * z.h * 5);
    nn::parallel_for(z.h, [&](int64_t y0, int64_t y1) {
        for (int64_t y = y0; y < y1; ++y) {
            const float gy = z.h > 1 ? -1.0f + 2.0f * (float)y / (float)(z.h - 1) : -1.0f;
            for (int x = 0; x < z.w; ++x) {
                const size_t i = (size_t)y * z.w + x;
                float* d = &in.detail[i * 5];
                for (int c = 0; c < 3; ++c) d[c] = img[i * 3 + c] * 2.0f - 1.0f;
                d[3] = z.w > 1 ? -1.0f + 2.0f * (float)x / (float)(z.w - 1) : -1.0f;
                d[4] = gy;
            }
        }
    });
    if (stage_dump().on()) {
        if (shrunk.empty()) in.rgb.assign(rgb, rgb + (size_t)width * height * 3);
        else in.rgb = std::move(shrunk);
    }
    return in;
}

struct Predictor::Impl {
    Network net;

    // The raw head at the working size (`work`, when asked for) and at
    // out_w x out_h (`out`, empty when that is `work`), and the geometry scale.
    struct Pass {
        Size z;
        std::vector<float> work, out;
        float scale = 0.0f;
    };
    Pass run(const Input& in, bool keep_work);
};

Predictor::Impl::Pass Predictor::Impl::run(const Input& in, bool keep_work) {
    NN_CHECK(net.loaded, "ssnet: no model loaded");
    NN_CHECK(in.width > 0 && in.height > 0 && in.out_width > 0 && in.out_height > 0 &&
                 in.encoder.size() == (size_t)in.enc_width * in.enc_height * 3 &&
                 in.detail.size() == (size_t)in.width * in.height * 5,
             "ssnet: an input prepare() did not make");
    Pass pass;
    const Size z = pass.z = {in.width, in.height, in.enc_width, in.enc_height};
    const int out_w = in.out_width, out_h = in.out_height;

    const int C = net.channels;
    const bool resize = out_w != z.w || out_h != z.h;
    auto bytes = [](int64_t floats) { return vk::Arena::alignedBytes((uint64_t)floats * 4); };
    const uint64_t inputs = bytes((int64_t)z.he * z.we * 3) + bytes((int64_t)z.h * z.w * 5) +
                            bytes((int64_t)z.h * z.w * C) + bytes(1);
    const uint64_t after =
        std::max(net.planArena(z.he, z.we, z.h, z.w), resize ? bytes((int64_t)out_h * out_w * C) : 0);
    // The plan is exact to the byte where measured; the margin is for a kernel
    // that starts taking scratch.
    net.arena.reserve(inputs + after + after / 32 + (8ull << 20));
    const uint64_t cap = net.arena.capacity();
    const nn::StageDump& dump = stage_dump();
    {
        vk::ArenaScope scope(net.arena);
        Tensor vit = nn::arena_tensor(net.arena, DType::F32, z.he, z.we, 3, 1, 3);
        Tensor det = nn::arena_tensor(net.arena, DType::F32, z.h, z.w, 5, 1, 3);
        Tensor raw = nn::arena_tensor(net.arena, DType::F32, z.h, z.w, C, 1, 3);
        Tensor scale = nn::arena_tensor(net.arena, DType::F32, 1);
        nn::tensor_from_host(vit, in.encoder.data(), (int64_t)in.encoder.size());
        nn::tensor_from_host(det, in.detail.data(), (int64_t)in.detail.size());
        net.forward(vit, det, raw, net.scale_head ? scale : Tensor());
        if (keep_work || !resize || dump.on()) {
            pass.work.resize((size_t)z.h * z.w * C);
            nn::tensor_to_host(raw, pass.work.data(), (int64_t)pass.work.size());
        }
        if (resize) {
            Tensor out = nn::arena_tensor(net.arena, DType::F32, out_h, out_w, C, 1, 3);
            nn::resize_bilinear(out, raw);
            pass.out.resize((size_t)out_h * out_w * C);
            nn::tensor_to_host(out, pass.out.data(), (int64_t)pass.out.size());
        } else if (!keep_work) {
            pass.out.swap(pass.work);
        }
        if (net.scale_head) nn::tensor_to_host(scale, &pass.scale, 1);
    }
    NN_CHECK(net.arena.capacity() == cap,
             "ssnet: the arena grew from %.0f to %.0f MB mid-pass; planArena is wrong",
             (double)cap / 1e6, (double)net.arena.capacity() / 1e6);
    NN_LOG_DEBUG("[ssnet] %dx%d (encoder %dx%d): arena peak %.0f of %.0f MB\n", z.w, z.h, z.we,
                 z.he, (double)net.arena.highWater() / 1e6, (double)cap / 1e6);

    if (dump.on()) {
        if (!in.rgb.empty()) dump.host("rgb", in.rgb.data(), {1, z.h, z.w, 3});
        const std::vector<float>& work = pass.work.empty() ? pass.out : pass.work;
        if (!work.empty()) dump.host("raw", work.data(), {1, z.h, z.w, C});
        dump.host("scale", &pass.scale, {1});
    }
    return pass;
}

Predictor::Predictor() : impl_(new Impl) {}
Predictor::~Predictor() { unload(); }

void Predictor::load(const std::string& id_or_path) {
    unload();
    impl_->net.load(resolve_model(id_or_path));
}

bool Predictor::loaded() const { return impl_->net.loaded; }

void Predictor::unload() {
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

std::vector<float> Predictor::forward(const Input& in) {
    return std::move(impl_->run(in, false).out);
}

std::vector<float> Predictor::forward(const float* rgb, int width, int height, int out_w,
                                      int out_h, const Options& opts) {
    return forward(prepare(rgb, width, height, out_w, out_h, opts));
}

Geometry Predictor::geometry(const float* rgb, int width, int height, int out_w, int out_h,
                             const GeometryOptions& opts) {
    return geometry(prepare(rgb, width, height, out_w, out_h, opts), opts);
}

Geometry Predictor::geometry(const Input& in, const GeometryOptions& opts) {
    NN_CHECK(loaded() && task() == Task::Geometry, "ssnet: no geometry model loaded");
    auto need = [&](const char* name, int channels) {
        const Output* o = output(name);
        NN_CHECK(o && o->channels == channels, "ssnet: this geometry pack has no %d-channel %s",
                 channels, name);
        return o->first;
    };
    const int ray = need("rays", 3), nrm = need("normal", 3), logd = need("logd", 1);
    const int sky = need("sky", 1), valid = need("valid", 1);
    const int C = channels();

    Impl::Pass p = impl_->run(in, true);
    const int out_w = in.out_width, out_h = in.out_height;
    Geometry g;
    g.width = out_w;
    g.height = out_h;
    g.log_scale = p.scale;
    g.median = masked_median(p.work, p.z.w, p.z.h, C, logd, sky, valid);
    const float shift = p.scale - g.median;
    const std::vector<float>& out = p.out.empty() ? p.work : p.out;
    const size_t n = (size_t)out_w * out_h;
    g.mask.assign(n, 0.0f);
    if (opts.want_depth) g.depth.assign(n, 0.0f);
    if (opts.want_normal) g.normal.assign(n * 3, 0.0f);
    const double cx = opts.cx >= 0.0 ? opts.cx : 0.5 * out_w;
    const double cy = opts.cy >= 0.0 ? opts.cy : 0.5 * out_h;
    const double fy = opts.fy > 0.0 ? opts.fy : opts.fx;
    nn::parallel_for(out_h, [&](int64_t y0, int64_t y1) {
        for (int64_t y = y0; y < y1; ++y)
            for (int x = 0; x < out_w; ++x) {
                const size_t i = (size_t)y * out_w + x;
                const float* v = &out[i * C];
                const float m = std::fmin(sigmoid(v[valid]), 1.0f - sigmoid(v[sky]));
                g.mask[i] = m;
                if (m < 0.5f) continue;
                if (opts.want_normal) {
                    // Offsets from the forward axis, normalized as F.normalize does.
                    const float a = v[nrm], b = v[nrm + 1], c = v[nrm + 2] - 1.0f;
                    const float inv = 1.0f / std::fmax(std::sqrt(a * a + b * b + c * c), 1e-12f);
                    g.normal[i * 3] = a * inv;
                    g.normal[i * 3 + 1] = b * inv;
                    g.normal[i * 3 + 2] = c * inv;
                }
                if (!opts.want_depth) continue;
                float d = std::exp(std::fmin(11.0f, std::fmax(-10.0f, v[logd] + shift)));
                if (!opts.distance) {
                    if (opts.fx > 0.0) {
                        const double u = (x + 0.5 - cx) / opts.fx, w = (y + 0.5 - cy) / fy;
                        d = (float)(d / std::sqrt(u * u + w * w + 1.0));
                    } else {
                        const float a = v[ray], b = v[ray + 1], c = v[ray + 2] + 1.0f;
                        const float z = c / std::fmax(std::sqrt(a * a + b * b + c * c), 1e-12f);
                        d = z > 1e-6f ? d * z : 0.0f;
                    }
                }
                g.depth[i] = d;
            }
    });
    return g;
}

}  // namespace ssnet
