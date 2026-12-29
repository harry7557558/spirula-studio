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
    const bool half = net.refiner.loaded;
    NN_CHECK(half == (in.half_width > 0),
             half ? "ssnet: a fast pack's input comes from Predictor::prepare"
                  : "ssnet: a half-size input for a full-size pack");
    Pass pass;
    Size& z = pass.z;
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
    const bool resize = out_w != z.w || out_h != z.h;
    auto bytes = [](int64_t floats) { return vk::Arena::alignedBytes((uint64_t)floats * 4); };
    const uint64_t inputs = bytes((int64_t)z.he * z.we * 3) + bytes(branch * 5) +
                            (half ? bytes(branch * 12) : 0) + bytes((int64_t)z.h * z.w * C) +
                            bytes(1);
    const uint64_t plan = half ? net.planHalfArena(z.he, z.we, z.bh, z.bw, z.h, z.w)
                               : net.planArena(z.he, z.we, z.h, z.w);
    const uint64_t after = std::max(plan, resize ? bytes((int64_t)out_h * out_w * C) : 0);
    // The plan is exact to the byte where measured; the margin is for a kernel
    // that starts taking scratch.
    net.arena.reserve(inputs + after + after / 32 + (8ull << 20));
    const uint64_t cap = net.arena.capacity();
    const nn::StageDump& dump = stage_dump();
    {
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

void Predictor::load(const std::string& id_or_path, const std::string& refiner) {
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
